#include <QRegularExpression>
#include <QDeadlineTimer>
#include "PluginNetwork.h"
#include "platform/Http.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QHostAddress>
#include <QEventLoop>
#include <QMutex>
#include <QTimer>
#include <windows.h>
#include <winhttp.h>

namespace ws {
using namespace Qt::StringLiterals;
namespace {
class SystemProxies final : public QNetworkProxyFactory {
public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override { return systemProxyForQuery(query); }
};
QMutex proxyLock;
QNetworkProxy chosenProxy;
}

QNetworkProxy updateProxy()
{
    const QMutexLocker lock(&proxyLock);
    return chosenProxy;
}

namespace http {
namespace {
using Allowed = std::function<bool(const QUrl&)>;
// steady：收到数据就重新计时，用于下载；否则 timeout 限制整次请求。
Response transfer(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,bool steady,
                  const Allowed& allowed,const Sink& sink)
{
    QNetworkAccessManager network;
    QDeadlineTimer deadline(timeout);
    QUrl url(address,QUrl::StrictMode);
    for (int step=0;step<5 && !deadline.hasExpired();++step) {
        const auto host=url.host().toLower().remove(QRegularExpression(u"\\.+$"_s));
        const bool local=QHostAddress(host).isLoopback();
        if (!url.isValid() || host.isEmpty() || !url.userInfo().isEmpty() || (url.scheme()!=u"http" && url.scheme()!=u"https")
            || host==u"lcstp.com" || host.endsWith(u".lcstp.com") || qEnvironmentVariableIsSet("LINUXSHUN_PREVIEW")
            || (qEnvironmentVariableIsSet("LINUXSHUN_NESTED") && !local) || (allowed && !allowed(url))) return {.error=EACCES};
        if (local) network.setProxy(QNetworkProxy::NoProxy);
        else if (const auto proxy=updateProxy();proxy.type()==QNetworkProxy::DefaultProxy) network.setProxyFactory(new SystemProxies);
        else network.setProxy(proxy);
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
        req.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
        for (const auto& [key,value] : headers) req.setRawHeader(key.toUtf8(),value.toUtf8());
        auto* reply=network.get(req);
        reply->setReadBufferSize(steady ? 1 << 20 : 32768);
        QEventLoop loop;
        QTimer limit;
        limit.setSingleShot(true);
        bool stopped=false;
        const auto drain=[&]{
            const auto data=reply->readAll();
            if (steady && !data.isEmpty()) {
                deadline.setRemainingTime(timeout);
                limit.start(timeout);
            }
            if (!stopped && !data.isEmpty() && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==200
                && !sink(data.data(),data.size())) {
                stopped=true;
                reply->abort();
            }
        };
        QObject::connect(reply,&QIODevice::readyRead,&loop,drain);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        QObject::connect(&limit,&QTimer::timeout,&loop,&QEventLoop::quit);
        limit.start(int(deadline.remainingTime()));
        if (!reply->isFinished()) loop.exec();
        if (!reply->isFinished()) return {.error=ETIMEDOUT};
        if (!stopped) drain();
        const auto next=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!next.isEmpty()) {
            auto redirect=url.resolved(next);
            if (url.scheme()==u"https" && redirect.scheme()!=u"https") return {.error=EACCES};
            url=redirect;
            continue;
        }
        // 有 HTTP 错误码就算得到了回答，error 只留给连接中断。
        const int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        return {.status=status,
            .error=status>=400 ? 0ul : static_cast<unsigned long>(reply->error()),.finalUrl=url.toString(),.contentType=reply->header(QNetworkRequest::ContentTypeHeader).toString(),
            .etag=QString::fromLatin1(reply->rawHeader("ETag"))};
    }
    return {.error=ELOOP};
}
Response collect(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,qsizetype maximum,
                 const Allowed& allowed,const Progress& progress)
{
    QByteArray body;
    bool stopped=false;
    auto response=transfer(address,headers,timeout,bool(progress),allowed,[&](const char* bytes,qsizetype length) {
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
}
void setProxy(Proxy mode,const QString& server)
{
    const QUrl url(u"http://"_s+server);
    const QMutexLocker lock(&proxyLock);
    if (mode==Proxy::Named) chosenProxy=QNetworkProxy(QNetworkProxy::HttpProxy,url.host(),url.port());
    else chosenProxy=QNetworkProxy(mode==Proxy::None ? QNetworkProxy::NoProxy : QNetworkProxy::DefaultProxy);
}
QString proxyServer()
{
    const auto proxy=updateProxy();
    return proxy.type()==QNetworkProxy::HttpProxy ? u"%1:%2"_s.arg(proxy.hostName()).arg(proxy.port()) : QString();
}
Response get(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,
             qsizetype maximum,Session,const Progress& progress)
{
    return collect(address,headers,timeout,maximum,{},progress);
}
Response stream(const QString& address,const QList<std::pair<QString,QString>>& headers,int timeout,const Sink& sink)
{
    return transfer(address,headers,timeout,false,{},sink);
}
}

plugin::gallery::Fetcher pluginFetcher(int timeout)
{
    return [timeout](const QString& address,qint64 maximum,const plugin::gallery::Progress& progress) -> plugin::gallery::Fetched {
        // 只连 GitHub。发布文件会转到它自己的存储域名。开发用的 WINSHUN_PLUGIN_INDEX 可以指向本机。
        const auto allowed=[](const QUrl& url) {
            const auto host=url.host().toLower();
            if (url.scheme()==u"https" && (host==u"github.com" || host.endsWith(u".githubusercontent.com"))) return true;
            return qEnvironmentVariableIsSet("LINUXSHUN_PLUGIN_INDEX") && QHostAddress(host).isLoopback();
        };
        auto got=http::collect(address,{},timeout,maximum,allowed,progress ? progress : [](qint64){return true;});
        // 和 WinHTTP 的约定一致：HTTP 错误由状态码说明，error 只表示没有得到回答。
        unsigned long error=0;
        if (got.status==0) switch (got.error) {
            case QNetworkReply::HostNotFoundError: error=ERROR_WINHTTP_NAME_NOT_RESOLVED; break;
            case QNetworkReply::TimeoutError: case ETIMEDOUT: error=ERROR_WINHTTP_TIMEOUT; break;
            case QNetworkReply::OperationCanceledError: error=ERROR_CANCELLED; break;
            default: error=got.error ? got.error : ERROR_CANCELLED;
        }
        return {got.status,std::move(got.body),error};
    };
}
}
