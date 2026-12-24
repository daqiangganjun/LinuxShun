#include "Updater.h"
#include "PackageConfig.h"
#include "../packaging/Session.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <openssl/evp.h>
#include "Settings.h"
#include "platform/Http.h"
#include "Unsupported.h"
#include "platform/IniStore.h"
#include <QDesktopServices>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
namespace ws {
namespace {
class QNetworkProxyFactoryForSystem final : public QNetworkProxyFactory {
public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override
    {
        return systemProxyForQuery(query);
    }
};
QNetworkProxy networkProxy;
ini::Store& state() { return ini::Store::of(Settings::dataDir() + u"/update.ini"_s); }
QUrl feed()
{
    if (qEnvironmentVariableIsSet("WINSHUN_PREVIEW")) return {};
    if (qEnvironmentVariableIsSet("WINSHUN_UPDATE_FEED")) {
        const QUrl url(qEnvironmentVariable("WINSHUN_UPDATE_FEED"), QUrl::StrictMode);
        if (url.scheme() == u"http" && QHostAddress(url.host()).isLoopback() && url.userInfo().isEmpty()) return url;
        return {};
    }
    if (qEnvironmentVariableIsSet("WINSHUN_NESTED")) return {};
    return QUrl(u"https://api.github.com/repos/daqiangganjun/LinuxShun/releases/latest"_s);
}
const QRegularExpression versionPattern(u"^v?[0-9]{1,8}(?:\\.[0-9]{1,8}){2,3}\\z"_s);
QUrl releasePage(const QString& version)
{
    QString page = u"https://github.com/daqiangganjun/LinuxShun/releases"_s;
    if (versionPattern.match(version).hasMatch()) page += u"/tag/v"_s + release::normalized(version);
    return QUrl(page);
}
}

QNetworkProxy updateProxy() { return networkProxy; }
bool Updater::scoopRuns() const { return false; }
void http::setProxy(http::Proxy mode, const QString& server)
{
    if (mode == Proxy::Named) {
        const QUrl url(u"http://"_s + server);
        networkProxy = QNetworkProxy(QNetworkProxy::HttpProxy, url.host(), url.port());
    } else networkProxy = QNetworkProxy(mode == Proxy::None ? QNetworkProxy::NoProxy : QNetworkProxy::DefaultProxy);
}

namespace {
QNetworkAccessManager* networkFor(QObject* parent, const QUrl& url)
{
    auto* network = new QNetworkAccessManager(parent);
    if (url.scheme() == u"http") network->setProxy(QNetworkProxy::NoProxy);
    else if (updateProxy().type() == QNetworkProxy::DefaultProxy)
        network->setProxyFactory(new QNetworkProxyFactoryForSystem);
    else network->setProxy(updateProxy());
    return network;
}

void configure(QNetworkRequest& request)
{
    request.setTransferTimeout(15000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setRawHeader("User-Agent", "LinuxShun");
}
}

void Updater::check(bool manual)
{
    if (m_checking || m_stage != Stage::Idle) return;
    if (m_retryAfter > QDateTime::currentDateTimeUtc()) {
        if (manual) finishCheck(429, {}, 0, {}, true);
        return;
    }
    const auto url = feed();
    if (!url.isValid()) {
        if (manual) { m_problem = tr("当前会话不允许检查更新"); emit changed(); }
        return;
    }
    m_problem.clear();
    m_checking = true;
    emit changed();
    auto* network = networkFor(this, url);
    QNetworkRequest request(url);
    configure(request);
    request.setRawHeader("Accept", "application/vnd.github+json");
    if (!m_etag.isEmpty()) request.setRawHeader("If-None-Match", m_etag.toLatin1());
    auto* reply = network->get(request);
    connect(reply, &QNetworkReply::readyRead, this, [reply] {
        if (reply->bytesAvailable() > 4 * 1024 * 1024) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, network, manual] {
        network->deleteLater();
        int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 403 || status == 429) {
            const auto now = QDateTime::currentDateTimeUtc();
            auto seconds = std::max(reply->rawHeader("Retry-After").toLongLong(),
                                    reply->rawHeader("X-RateLimit-Reset").toLongLong() - now.toSecsSinceEpoch());
            m_retryAfter = now.addSecs(seconds > 0 ? qMin(seconds, 86400LL) : 3600);
            state().setValue(u"RetryAfter"_s, m_retryAfter);
        }
        if (status == 200 && reply->error() != QNetworkReply::NoError) status = 0;
        finishCheck(status, reply->isOpen() ? reply->readAll() : QByteArray(), reply->error(),
                    QString::fromLatin1(reply->rawHeader("ETag")), manual);
    });
}
void Updater::finishCheck(int status, const QByteArray& body, unsigned long error, const QString& etag, bool manual)
{
    m_checking = false;
    auto failCheck = [&](const QString& message) {
        if (manual) m_problem = message;
        else if (status != 403 && status != 429) qWarning("Release check failed: HTTP %d, network %lu", status, error);
        emit changed();
    };
    if (status == 403 || status == 429)
        return failCheck(tr("GitHub 请求已达限额，请在 %1 后重试。").arg(m_retryAfter.toLocalTime().toString(Qt::TextDate)));
    if (status == 200) {
        const auto json = QJsonDocument::fromJson(body).object();
        auto info = release::parse(body);
        const auto notes = json.value(u"body"_s);
        if (!info || !versionPattern.match(json.value(u"tag_name"_s).toString()).hasMatch()
            || (!notes.isUndefined() && !notes.isNull() && !notes.isString()))
            return failCheck(tr("GitHub 发布信息格式错误"));
        info->notes.remove(QRegularExpression(uR"(!\[[^\]\n]*\](?:\([^\n]*?\)|\[[^\]\n]*\])?|<[^>]*>)"_s));
        if (availableVersion() != info->version) m_installProblem.clear();
        m_noReleases = false;
        m_release = release::isNewer(info->version, currentVersion()) ? info : std::nullopt;
        m_etag = etag;
    } else if (status == 404) {
        m_release.reset();
        m_noReleases = true;
        m_etag.clear();
    } else if (status != 304 || m_etag.isEmpty()) {
        return failCheck(tr("检查更新失败，请检查网络连接（HTTP %1，%2）。").arg(status).arg(error));
    }
    m_checkedThisRun = true;
    m_lastChecked = QDateTime::currentDateTime();
    state().setValue(u"LastChecked"_s, m_lastChecked);
    m_problem.clear();
    if (manual && m_release) {
        noteShown();
        emit changed();
        emit found(true);
    } else {
        emit changed();
        if (!manual) announceIfDue();
    }
}
void Updater::openDownloadPage() { QDesktopServices::openUrl(releasePage(availableVersion())); }
void Updater::openDownloads() { openDownloadPage(); }
#include "../packaging/UpdateJob.inc"
void Updater::setReporting(bool on) { if (on) unsupported("Updater::setReporting"); }
void Updater::fetchUserCounts() { unsupported("Updater::fetchUserCounts"); }
void Updater::afterStart()
{
    if (!packageInstall()) return;
    const auto target = state().value(u"PendingVersion"_s).toString();
    if (target.isEmpty()) return;
    state().setValue(u"PendingVersion"_s, QString());
    if (!versionPattern.match(target).hasMatch()) return;
    QTimer::singleShot(1s, this, [this, target] {
        if (!release::isNewer(target, currentVersion())) {
            emit notice(tr("Win顺 已更新"), currentVersion());
            return;
        }
        m_release.emplace();
        m_release->version = target;
        m_installProblem = tr("未能完成安装，当前仍为 %1。请检查软件包管理器的错误记录。").arg(currentVersion());
        emit changed();
        emit found(true);
    });
}
void Updater::copyScoopCommand() { unsupported("Updater::copyScoopCommand"); }
void Updater::skipPluginsWait() { unsupported("Updater::skipPluginsWait"); }
}
