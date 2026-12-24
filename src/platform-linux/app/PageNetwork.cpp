#include <QRegularExpression>
#include <QDeadlineTimer>
#include "platform/Http.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QHostAddress>
#include <QEventLoop>
#include <QTimer>

namespace ws::http {
using namespace Qt::StringLiterals;
Response get(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,
             qsizetype maximum,Session,const Progress& progress)
{
    QByteArray body;
    bool stopped=false;
    auto response=stream(address,headers,timeout,[&](const char* bytes,qsizetype length) {
        if ((maximum>0 && length>maximum-body.size()) || (progress && !progress(body.size()+length))) {
            stopped=true;
            return false;
        }
        body.append(bytes,length);
        return true;
    });
    if (stopped || response.error) response.status=0;
    else response.body=std::move(body);
    return response;
}
Response stream(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,const Sink& sink)
{
    QNetworkAccessManager network;
    QDeadlineTimer deadline(timeout);
    QUrl url(address,QUrl::StrictMode);
    for (int step=0;step<5 && !deadline.hasExpired();++step) {
        const auto host=url.host().toLower().remove(QRegularExpression(u"\\.+$"_s));
        const bool local=QHostAddress(host).isLoopback();
        if (!url.isValid() || host.isEmpty() || !url.userInfo().isEmpty() || (url.scheme()!=u"http" && url.scheme()!=u"https")
            || host==u"lcstp.com" || host.endsWith(u".lcstp.com") || qEnvironmentVariableIsSet("WINSHUN_PREVIEW")
            || (qEnvironmentVariableIsSet("WINSHUN_NESTED") && !local)) return {.error=EACCES};
        if (local) network.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
        for (const auto& [key,value] : headers) req.setRawHeader(key.toUtf8(),value.toUtf8());
        auto* reply=network.get(req);
        reply->setReadBufferSize(32768);
        QEventLoop loop;
        QObject::connect(reply,&QIODevice::readyRead,&loop,[&]{
            const auto data=reply->readAll();
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200 && !sink(data.data(),data.size()))
                reply->abort();
        });
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        QTimer::singleShot(int(deadline.remainingTime()),&loop,&QEventLoop::quit);
        if (!reply->isFinished()) loop.exec();
        if (!reply->isFinished()) return {.error=ETIMEDOUT};
        const auto next=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!next.isEmpty()) {
            auto redirect=url.resolved(next);
            if (url.scheme()==u"https" && redirect.scheme()!=u"https") return {.error=EACCES};
            url=redirect;
            continue;
        }
        return {.status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),
            .error=static_cast<unsigned long>(reply->error()),.finalUrl=url.toString(),.contentType=reply->header(QNetworkRequest::ContentTypeHeader).toString()};
    }
    return {.error=ELOOP};
}
}
