static Response request(const char* method, const std::string& address, const std::string& body,
    const std::string& authorization, int budgetMs, const std::atomic_bool* canceled,
    const std::map<std::string,std::string>& headers, const OnData& data, const DownloadSink& sink = {})
{
    using namespace Qt::StringLiterals;
    const auto unsafe=[](const std::string& value){ return value.find_first_of("\r\n\0",0,3)!=std::string::npos; };
    if (unsafe(authorization)) return {0,{},ERROR_INVALID_PARAMETER};
    for (const auto& [key,value]:headers)
        if (unsafe(key) || key.find(':')!=std::string::npos || unsafe(value)) return {0,{},ERROR_INVALID_PARAMETER};
    const bool post=std::string_view(method)=="POST";
    QDeadlineTimer until(std::max(budgetMs,0));
    QUrl url(QString::fromStdString(address),QUrl::StrictMode);
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED") && url.host()==u"api.dictionaryapi.dev") {
        const QUrl fixture(qEnvironmentVariable("LINUXSHUN_TEST_SERVICE"));
        if (!loopbackUrl(fixture)) return {0,{},ERROR_WINHTTP_CANNOT_CONNECT};
        url=fixture.resolved(QUrl(u"/lookup/"_s+url.fileName()));
    }
    const bool local=loopbackUrl(url);
    QNetworkAccessManager manager;
    for (int hop=0; hop<6; ++hop) {
        if (canceled && *canceled) return {0,{},ERROR_CANCELLED};
        QString host=url.host().toLower();
        while (host.endsWith(u'.')) host.chop(1);
        if (!url.isValid() || host.isEmpty() || !url.userInfo().isEmpty() || local!=loopbackUrl(url)
            || (url.scheme()!=u"https" && !(local && url.scheme()==u"http"))
            || host==u"lcstp.com" || host.endsWith(u".lcstp.com") || host==u"cnb.cool" || host.endsWith(u".cnb.cool"))
            return {0,{},ERROR_WINHTTP_INVALID_URL};
        manager.setProxy(ws::network::proxy(url));
        Response result;
        result.host=(local ? host+u':' + QString::number(url.port(80)) : host).toStdString();
        QNetworkRequest query(url);
        query.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        if (post) {
            query.setRawHeader("Content-Type","application/json");
            if (!authorization.empty()) query.setRawHeader("Authorization",QByteArray::fromStdString(authorization));
            for (auto& [key,value]:headers) query.setRawHeader(QByteArray::fromStdString(key),QByteArray::fromStdString(value));
        }
        QEventLoop loop;
        auto* reply=post ? manager.post(query,QByteArray::fromStdString(body)) : manager.get(query);
        reply->setReadBufferSize(256*1024);
        QTimer timer;
        QObject::connect(&timer,&QTimer::timeout,&loop,[&] {
            if (canceled && *canceled) result.error=ERROR_CANCELLED;
            else if (until.hasExpired()) result.error=ERROR_WINHTTP_TIMEOUT;
            if (result.error) reply->abort();
        });
        timer.start(10);
        size_t count=0;
        auto receive=[&] {
            result.status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            while (!result.error && reply->bytesAvailable()) {
                auto part=reply->read(256*1024);
                if (part.isEmpty()) break;
                if (result.status>=300 && result.status<400) continue;
                count+=part.size();
                const std::string_view chunk(part.constData(),part.size());
                const bool ok=result.status>=200 && result.status<300;
                if (count>((sink && ok ? 128u:8u)<<20)) result.error=ERROR_FILE_TOO_LARGE;
                else if (sink && ok) {
                    if (!sink(chunk)) result.error=ERROR_CANCELLED;
                } else result.body.append(chunk);
                if (result.error) { reply->abort(); break; }
                if (ok && data) data(chunk);
            }
        };
        QObject::connect(reply,&QIODevice::readyRead,&loop,receive);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        if (!reply->isFinished()) loop.exec();
        receive();
        timer.stop();
        QObject::disconnect(reply,nullptr,&loop,nullptr);
        if (canceled && *canceled) result.error=ERROR_CANCELLED;
        if (result.error) return result;
        const auto target=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (result.status>=300 && result.status<400 && !target.isEmpty()) {
            auto next=url.resolved(target);
            if (post && ((result.status!=307 && result.status!=308) || next.host()!=url.host()
                || next.scheme()!=url.scheme() || next.port()!=url.port())) return result;
            url=next;
            continue;
        }
        if (!result.status || (reply->error() && result.status<400)) {
            switch(reply->error()) {
            case QNetworkReply::HostNotFoundError: result.error=ERROR_WINHTTP_NAME_NOT_RESOLVED; break;
            case QNetworkReply::SslHandshakeFailedError: result.error=ERROR_WINHTTP_SECURE_FAILURE; break;
            case QNetworkReply::ConnectionRefusedError: result.error=ERROR_WINHTTP_CANNOT_CONNECT; break;
            default: result.error=ERROR_WINHTTP_CONNECTION_ERROR;
            }
        }
        return result;
    }
    return {0,{},ERROR_WINHTTP_INVALID_URL};
}
