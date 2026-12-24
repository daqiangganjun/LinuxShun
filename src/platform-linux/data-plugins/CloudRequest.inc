Response send(const Request& q)
{
    QDeadlineTimer until(std::max(1,q.budgetMs));
    QUrl url(QString::fromStdString(q.url));
    QNetworkAccessManager manager;
    bool strip=false;
    const auto method=QByteArray::fromStdString(q.method);
    Response r;
    for (int hop=0;hop<6;++hop) {
        r={};
        r.host=url.host().toStdString();
        auto failure=[&](DWORD code){return Response{0,{},code,r.host};};
        if (q.canceled && *q.canceled) return failure(ERROR_CANCELLED);
        if (until.hasExpired()) return failure(ERROR_WINHTTP_TIMEOUT);
        if (!ws::network::allowed(url) || (!loopbackUrl(url) && url.scheme()!=u"https")) return failure(ERROR_WINHTTP_INVALID_URL);
        manager.setProxy(ws::network::proxy(url));
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
        request.setRawHeader("User-Agent","LinuxShun");
        request.setRawHeader("Accept-Encoding","identity");
        if (!strip) for (const auto& [name,value]:q.headers) {
            if (value.find_first_of("\n\r")!=std::string::npos) return failure(ERROR_INVALID_PARAMETER);
            request.setRawHeader(QByteArray::fromStdString(name),QByteArray::fromStdString(value));
        }
        auto reply=manager.sendCustomRequest(request,method,QByteArray::fromStdString(q.body));
        reply->setReadBufferSize(256*1024);
        QEventLoop loop;
        QTimer timer;
        auto pull=[&]{
            const auto bytes=reply->readAll();
            if (r.body.size()+bytes.size()>q.maxBody) {r.error=ERROR_FILE_TOO_LARGE;reply->abort();}
            else r.body.append(bytes.constData(),bytes.size());
        };
        QObject::connect(reply,&QIODevice::readyRead,&loop,pull);
        QObject::connect(&timer,&QTimer::timeout,&loop,[&] {
            if (q.canceled && *q.canceled) r.error=ERROR_CANCELLED;
            else if (until.hasExpired()) r.error=ERROR_WINHTTP_TIMEOUT;
            if (r.error) reply->abort();
        });
        timer.start(20);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        if (!reply->isFinished()) loop.exec();
        if (r.error) return failure(r.error);
        if (reply->bytesAvailable()) pull();
        if (r.error) return failure(r.error);
        r.status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toUInt();
        if (!r.status) return failure(reply->error()==QNetworkReply::SslHandshakeFailedError?ERROR_WINHTTP_SECURE_FAILURE:
            reply->error()==QNetworkReply::HostNotFoundError?ERROR_WINHTTP_NAME_NOT_RESOLVED:ERROR_WINHTTP_CANNOT_CONNECT);
        if (r.status<400 && reply->error()!=QNetworkReply::NoError) return failure(ERROR_WINHTTP_CONNECTION_ERROR);
        if (method!="HEAD" && r.status>=200 && r.status<300 && r.status!=204 && reply->hasRawHeader("Content-Length")) {
            bool valid=false;
            const auto length=reply->rawHeader("Content-Length").trimmed().toULongLong(&valid);
            if (!valid || length!=r.body.size()) return failure(ERROR_WINHTTP_CONNECTION_ERROR);
        }
        const auto location=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (location.isEmpty() || r.status<300 || r.status>=400) return r;
        const auto next=url.resolved(location);
        const auto port=[](const QUrl& u){return u.port(u.scheme()==u"https" ? 443:80);};
        const bool same=next.scheme()==url.scheme() && next.host()==url.host() && port(next)==port(url);
        const bool read=method=="GET" || method=="HEAD";
        const bool preserve=r.status==307 || r.status==308;
        if (!(preserve || r.status==301 || r.status==302 || r.status==303) ||
            (!read && !(same && preserve)) || (url.scheme()==u"https" && next.scheme()!=u"https") ||
            loopbackUrl(url)!=loopbackUrl(next)) return r;
        strip|=!same;
        url=next;
    }
    return r;
}
