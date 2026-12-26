// org.freedesktop.portal.ScreenCast。交出 PipeWire 描述符和节点；授权凭据持久保存，下次静默恢复。
// 在 GNOME 50 上验证过。只能整屏投放（区域由取流方裁剪），屏幕由用户在系统对话框里选；不支持按窗口号投放。
#include "Portals.h"
#include "Portal.h"
#include "RemoteDesktop.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>

#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::portal {
namespace {
const auto interface = u"org.freedesktop.portal.ScreenCast"_s;

}

// 会话被系统结束（用户在面板里停止共享）时通知取流方。
class ClosedRelay final : public QObject {
    Q_OBJECT
public:
    ClosedRelay(QObject* parent, std::function<void()> lost) : QObject(parent), m_lost(std::move(lost)) {}
public slots:
    void closed() { m_lost(); }
private:
    const std::function<void()> m_lost;
};

namespace {
struct CastSession final : QObject {
    QString handle;
    int remote = -1;
    ~CastSession() override
    {
        closeSession(handle);
        if (remote >= 0) ::close(remote);
    }
};

QString tokenPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + u"/cast-token"_s;
}

class PortalCast final : public desktop::ScreenCast {
public:
    PortalCast() : m_version(version(interface)) {}
    const char* name() const override { return "portal"; }
    desktop::Support support() const override
    {
        if (m_version) return {desktop::State::NeedsConsent, "needs-consent", {}};
        return {desktop::State::Unsupported, "no-screencast-portal", u"当前桌面没有提供屏幕投放门户。"_s};
    }
    quint32 features() const override { return Region | CursorMetadata; }

    std::unique_ptr<QObject> open(const QRect& region, const QByteArray& window, int cursor, desktop::Stream& out,
                                  desktop::Support& result) override
    {
        result = {desktop::State::Failed, "cast-failed", u"屏幕投放启动失败，请在系统对话框里允许并选中要录的屏幕。"_s};
        if (!m_version) {
            result = support();
            return {};
        }
        if (!window.isEmpty()) {
            result = {desktop::State::Unsupported, "no-window-cast", u"当前桌面不支持直接录制指定窗口，请改为框选区域。"_s};
            return {};
        }
        auto session = std::make_unique<CastSession>();
        QVariantMap values;
        const auto ask = [&](const QString& method, QVariantList arguments, QVariantMap options) {
            QEventLoop loop;
            uint status = 2;
            Request::call(session.get(), interface, method, std::move(arguments), std::move(options), 120000,
                [&](uint code, const QVariantMap& results) {
                    status = code;
                    values = results;
                    loop.quit();
                });
            loop.exec(QEventLoop::ExcludeUserInputEvents);
            return status == 0;
        };
        if (!ask(u"CreateSession"_s, {}, {{u"session_handle_token"_s, token()}})) return {};
        session->handle = values.value(u"session_handle"_s).toString();
        const auto path = QVariant::fromValue(QDBusObjectPath(session->handle));
        QVariantMap select {{u"types"_s, 1u}, {u"multiple"_s, false}, {u"cursor_mode"_s, cursor == 2 ? 4u : cursor == 1 ? 2u : 1u}};
        if (m_version >= 4) {
            select.insert(u"persist_mode"_s, 2u);
            QFile saved(tokenPath());
            if (safeToken(tokenPath()) && saved.open(QIODevice::ReadOnly) && saved.size() <= 4096)
                select.insert(u"restore_token"_s, QString::fromUtf8(saved.readAll()));
        }
        if (!ask(u"SelectSources"_s, {path}, select) || !ask(u"Start"_s, {path, QString()}, {})) return {};

        const auto restore = values.value(u"restore_token"_s).toString().toUtf8();
        if (!restore.isEmpty() && restore.size() <= 4096 && safeToken(tokenPath())) {
            QDir().mkpath(QFileInfo(tokenPath()).path());
            QSaveFile file(tokenPath());
            if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
                || file.write(restore) != restore.size() || !file.commit())
                qWarning("Cannot persist screen cast restore token");
        }
        quint32 node = 0;
        QRect covers;
        const auto streams = values.value(u"streams"_s).value<QDBusArgument>();
        streams.beginArray();
        while (!streams.atEnd()) {
            quint32 id = 0;
            QVariantMap properties;
            streams.beginStructure();
            streams >> id >> properties;
            streams.endStructure();
            QPoint position;
            QSize size;
            const auto pair = [&](const char* key, int& x, int& y) {
                const auto argument = properties.value(QString::fromLatin1(key)).value<QDBusArgument>();
                if (argument.currentSignature() != u"(ii)") return;
                argument.beginStructure();
                argument >> x >> y;
                argument.endStructure();
            };
            pair("position", position.rx(), position.ry());
            pair("size", size.rwidth(), size.rheight());
            if (!node) {
                node = id;
                covers = QRect(position, size);
            }
        }
        streams.endArray();
        if (!node) return {};
        if (!region.isEmpty() && !covers.isEmpty() && !covers.contains(region)) {
            // 记住的是另一块屏：忘掉，下次重新选。
            forgetToken(tokenPath());
            result.reason = u"选中的屏幕不包含录制区域，请重试并选择区域所在的屏幕。"_s;
            return {};
        }
        auto call = QDBusMessage::createMethodCall(u"org.freedesktop.portal.Desktop"_s, u"/org/freedesktop/portal/desktop"_s,
                                                   interface, u"OpenPipeWireRemote"_s);
        call << path << QVariantMap();
        const QDBusReply<QDBusUnixFileDescriptor> reply = bus().call(call, QDBus::Block, 5000);
        if (!reply.isValid()) return {};
        session->remote = fcntl(reply.value().fileDescriptor(), F_DUPFD_CLOEXEC, 3);
        if (session->remote < 0) return {};
        if (out.lost)
            bus().connect({}, session->handle, u"org.freedesktop.portal.Session"_s, u"Closed"_s,
                          new ClosedRelay(session.get(), out.lost), SLOT(closed()));
        out.remote = session->remote;
        out.node = node;
        out.covers = covers;
        result = {desktop::State::Ready, "ok", {}};
        return session;
    }
private:
    const uint m_version;
};
}
std::unique_ptr<desktop::ScreenCast> makeScreenCast() { return std::make_unique<PortalCast>(); }
}
#include "ScreenCast.moc"
