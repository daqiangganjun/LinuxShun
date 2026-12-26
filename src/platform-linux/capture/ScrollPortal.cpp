#include "ScrollPortal.h"
#include "PointerWatch.h"
#include "ScrollInput.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QPointer>
#include <QGuiApplication>
#include <QTimer>
#include <QUuid>
#include <QDateTime>
#include <cmath>

using namespace Qt::StringLiterals;
namespace ws::capture {
namespace {
const QString portal = qEnvironmentVariableIsSet("LINUXSHUN_NESTED")
    ? u"org.linuxshun.TestPortal"_s : u"org.freedesktop.portal.Desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
const QString desktop = u"/org/freedesktop/portal/desktop"_s;
using pointerwatch::state;
using pointerwatch::current;
using pointerwatch::updated;
QString target;
QString session;

class Grant final : public QObject {
    Q_OBJECT
    QDBusConnection bus = QDBusConnection::sessionBus();
    QString path;
    QString request;
    std::function<void(bool)> done;
    int stage = 0;
    std::function<void(bool)> revoked;
    void step(const QString& method, QVariantList args, QVariantMap options)
    {
        const auto id = portalToken();
        options.insert(u"handle_token"_s, id);
        args.append(options);
        auto call = QDBusMessage::createMethodCall(portal, desktop, remote, method);
        call.setArguments(args);
        request = desktop + u"/request/"_s + bus.baseService().mid(1).replace(u'.', u'_') + u'/' + id;
        if (!bus.connect(portal, request, u"org.freedesktop.portal.Request"_s, u"Response"_s,
                this, SLOT(response(uint,QVariantMap)))) {
            finish(false);
            return;
        }
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 3000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](auto* reply) {
            if (reply->isError())
                finish(false);
            reply->deleteLater();
        });
    }
    void finish(bool granted)
    {
        if (!done)
            return;
        if (!granted)
            deleteLater();
        if (granted) {
            const std::lock_guard lock(state);
            session = path;
            revoked = done;
        }
        std::exchange(done, {})(granted);
    }
public:
    explicit Grant(QObject* owner) : QObject(owner) {}
    void start(std::function<void(bool)> callback)
    {
        done = std::move(callback);
        QTimer::singleShot(60000, this, [this] { finish(false); });
        step(u"CreateSession"_s, {}, {{u"session_handle_token"_s, portalToken()}});
    }
    ~Grant() override
    {
        if (!request.isEmpty())
            bus.send(QDBusMessage::createMethodCall(portal, request, u"org.freedesktop.portal.Request"_s, u"Close"_s));
        if (!path.isEmpty())
            bus.send(QDBusMessage::createMethodCall(portal, path, u"org.freedesktop.portal.Session"_s, u"Close"_s));
    }
private slots:
    void closed()
    {
        {
            const std::lock_guard lock(state);
            session.clear();
            updated.notify_all();
        }
        path.clear();
        pointerwatch::unwatchRegion();
        if (revoked)
            revoked(false);
        else
            finish(false);
        deleteLater();
    }
    void response(uint code, const QVariantMap& result)
    {
        request.clear();
        if (code || !done)
            return finish(false);
        if (stage++ == 0) {
            path = result.value(u"session_handle"_s).toString();
            if (!path.startsWith(desktop + u"/session/"_s))
                return finish(false);
            bus.connect(portal, path, u"org.freedesktop.portal.Session"_s, u"Closed"_s, this, SLOT(closed()));
            step(u"SelectDevices"_s, {QVariant::fromValue(QDBusObjectPath(path))}, {{u"types"_s, 2u}});
        } else if (stage == 2) {
            step(u"Start"_s, {QVariant::fromValue(QDBusObjectPath(path)), QString()}, {});
        } else {
            finish((result.value(u"devices"_s).toUInt() & 2u) != 0);
        }
    }
};
QPointer<Grant> grant;
}

namespace scrollportal {
void initialize(const QString& folder)
{
    pointerwatch::initialize(folder);
}
void pause()
{
    {
        const std::lock_guard lock(state);
        session.clear();
        updated.notify_all();
    }
    delete grant.data();
}
void release()
{
    pause();
    pointerwatch::unwatchRegion();
    const std::lock_guard lock(state);
    target.clear();
    current = {};
}
void begin(QObject* owner, const QRect& region)
{
    release();
    pointerwatch::watchRegion(owner, region);
}
bool authorized() { const std::lock_guard lock(state); return !session.isEmpty(); }
void ask(QObject* owner, const QRect&, std::function<void(bool)> done)
{
    pause();
    if (!pointerwatch::ready()) {
        done(false);
        return;
    }
    grant = new Grant(owner);
    grant->start(std::move(done));
}
}

struct ScrollInput::Uia {};
ScrollInput::ScrollInput(const QRect& region, bool horizontal)
    : m_region(region), m_horizontal(horizontal), m_prefersSendWheel(true) {}
ScrollInput::~ScrollInput() = default;
bool ScrollInput::pageScrollWheel() { return false; }
void ScrollInput::setOwnRects(std::vector<QRect> rects) { m_ownRects = std::move(rects); }
bool ScrollInput::cursorInRegion() const
{
    const std::lock_guard lock(state);
    return !session.isEmpty() && current.clear && !current.window.isEmpty() && m_region.contains(current.pixels)
        && (target.isEmpty() || target == current.window)
        && std::ranges::none_of(m_ownRects, [](const QRect& rect) { return rect.contains(current.pixels); });
}

ScrollResult ScrollInput::scroll(ScrollMethod method, double amount, int direction)
{
    if (method != ScrollMethod::SendWheel)
        return {method, ScrollNoPattern};
    if (!scrollportal::authorized())
        return {method, ScrollNoPattern};
    auto call = QDBusMessage::createMethodCall(portal, desktop, remote, u"NotifyPointerAxisDiscrete"_s);
    {
        // 每一格都等 KWin 在本次调用之后重新采样，积压的旧消息不能放行。
        std::unique_lock lock(state);
        const auto requested = QDateTime::currentMSecsSinceEpoch();
        updated.wait_for(lock, std::chrono::milliseconds(120), [&] { return session.isEmpty() || current.sampled > requested; });
        const auto age = QDateTime::currentMSecsSinceEpoch() - current.sampled;
        if (session.isEmpty() || current.sampled <= requested || age < 0 || age > 45 || !current.clear
            || current.window.isEmpty() || !m_region.contains(current.pixels)
            || std::ranges::any_of(m_ownRects,[&](auto rect){return rect.contains(current.pixels);})
            || (!target.isEmpty() && target != current.window))
            return {method, ScrollCursorOutside};
        if (current.keys)
            return {method, ScrollKeysHeld};
        target = current.window;
        call << QVariant::fromValue(QDBusObjectPath(session)) << QVariantMap{} << uint(m_horizontal)
             << direction * std::clamp(qRound(amount), 1, 6);
    }
    const auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 500);
    return {method, reply.type() == QDBusMessage::ErrorMessage ? ScrollFailed : ScrollOk};
}
double ScrollInput::uiaPercent() { return -1; }
ScrollCode ScrollInput::parkCursor(int) { return ScrollCursorOutside; }
bool ScrollInput::userMovedCursor() const { return !cursorInRegion(); }
void ScrollInput::releaseParkedCursor(bool) { m_cursorParked = false; }
}
#include "ScrollPortal.moc"
