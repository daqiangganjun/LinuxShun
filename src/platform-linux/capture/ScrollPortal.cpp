#include "ScrollPortal.h"
#include "PointerWatch.h"
#include "ScrollInput.h"
#include "desktop/portal/RemoteDesktop.h"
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
#include <condition_variable>
#include <mutex>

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
QString token; // 授权凭据，恢复时门户不再询问

class Grant final : public QObject {
    ws::portal::RemoteDesktop grant{this, portal, token, ws::portal::RemoteDesktop::Pointer, 3000};
    std::function<void(bool)> done;
    std::function<void(bool)> revoked;
    void finish(bool granted)
    {
        if (!done)
            return;
        if (!granted)
            deleteLater();
        if (granted) {
            const std::lock_guard lock(state);
            session = grant.session();
            revoked = done;
        }
        std::exchange(done, {})(granted);
    }
    void closed()
    {
        {
            const std::lock_guard lock(state);
            session.clear();
            updated.notify_all();
        }
        grant.close();
        pointerwatch::unwatchRegion();
        if (revoked)
            revoked(false);
        else
            finish(false);
        deleteLater();
    }
public:
    explicit Grant(QObject* owner) : QObject(owner)
    {
        connect(&grant, &ws::portal::RemoteDesktop::granted, this, [this] { finish(true); });
        connect(&grant, &ws::portal::RemoteDesktop::failed, this, [this] { finish(false); });
        connect(&grant, &ws::portal::RemoteDesktop::closed, this, &Grant::closed);
    }
    void start(std::function<void(bool)> callback)
    {
        done = std::move(callback);
        QTimer::singleShot(60000, this, [this] { finish(false); });
        grant.start();
    }
};
QPointer<Grant> grant;

scrollportal::Host hosted;
QPointer<QObject> waiting; // 正在等主程序的授权
bool allowed = false;      // state 锁内

void setAllowed(bool on)
{
    const std::lock_guard lock(state);
    allowed = on;
    updated.notify_all();
}
// 问一次授权状态；还在等用户点系统窗口就过一会儿再问。
void poll(QObject* wait, const QString& op, int tries, std::function<void(bool)> done)
{
    hosted({{u"op"_s, op}}, [wait = QPointer(wait), tries, done](const QJsonObject& reply, const QString& error) {
        if (!wait || wait != waiting) return;
        const auto current = reply.value(u"state"_s).toString();
        if (error.isEmpty() && current == u"asking" && tries < 200) {
            QTimer::singleShot(300, wait, [wait, tries, done] { poll(wait, u"state"_s, tries + 1, done); });
            return;
        }
        const bool granted = error.isEmpty() && current == u"connected" && reply.value(u"pointer"_s).toBool();
        setAllowed(granted);
        wait->deleteLater();
        done(granted);
    });
}
// 工作线程上同步发一格滚轮。
bool hostedWheel(int ticks, bool horizontal)
{
    struct Answer { std::mutex mutex; std::condition_variable ready; bool done = false, ok = false; };
    auto answer = std::make_shared<Answer>();
    QMetaObject::invokeMethod(qGuiApp, [answer, ticks, horizontal] {
        hosted({{u"op"_s, u"wheel"_s}, {u"ticks"_s, ticks}, {u"horizontal"_s, horizontal}},
            [answer](const QJsonObject&, const QString& error) {
                const std::lock_guard lock(answer->mutex);
                answer->done = true;
                answer->ok = error.isEmpty();
                answer->ready.notify_all();
            });
    }, Qt::QueuedConnection);
    std::unique_lock lock(answer->mutex);
    answer->ready.wait_for(lock, std::chrono::milliseconds(500), [&] { return answer->done; });
    return answer->ok;
}
}

namespace scrollportal {
void host(Host call) { hosted = std::move(call); }
void initialize(const QString& folder)
{
    token = folder + u"/scroll-input-token"_s;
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
    delete waiting.data();
    setAllowed(false);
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
bool authorized() { const std::lock_guard lock(state); return allowed || !session.isEmpty(); }
void ask(QObject* owner, const QRect&, std::function<void(bool)> done)
{
    pause();
    if (!pointerwatch::ready()) {
        done(false);
        return;
    }
    if (hosted) {
        waiting = new QObject(owner);
        poll(waiting, u"connect"_s, 0, std::move(done));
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
    return (allowed || !session.isEmpty()) && current.clear && !current.window.isEmpty() && m_region.contains(current.pixels)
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
        const auto gone = [] { return !allowed && session.isEmpty(); };
        updated.wait_for(lock, std::chrono::milliseconds(120), [&] { return gone() || current.sampled > requested; });
        const auto age = QDateTime::currentMSecsSinceEpoch() - current.sampled;
        if (gone() || current.sampled <= requested || age < 0 || age > 45 || !current.clear
            || current.window.isEmpty() || !m_region.contains(current.pixels)
            || std::ranges::any_of(m_ownRects,[&](auto rect){return rect.contains(current.pixels);})
            || (!target.isEmpty() && target != current.window))
            return {method, ScrollCursorOutside};
        if (current.keys)
            return {method, ScrollKeysHeld};
        target = current.window;
        const int steps = direction * std::clamp(qRound(amount), 1, 6);
        if (session.isEmpty()) {
            lock.unlock();
            // 门户的步数向下为正，主程序的滚轮向上、向右为正。
            if (hostedWheel(m_horizontal ? steps : -steps, m_horizontal)) return {method, ScrollOk};
            setAllowed(false); // 授权没了：下次打开自动滚动时重新走一遍
            return {method, ScrollFailed};
        }
        call << QVariant::fromValue(QDBusObjectPath(session)) << QVariantMap{} << uint(m_horizontal) << steps;
    }
    const auto reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 500);
    return {method, reply.type() == QDBusMessage::ErrorMessage ? ScrollFailed : ScrollOk};
}
double ScrollInput::uiaPercent() { return -1; }
ScrollCode ScrollInput::parkCursor(int) { return ScrollCursorOutside; }
bool ScrollInput::userMovedCursor() const { return !cursorInRegion(); }
void ScrollInput::releaseParkedCursor(bool) { m_cursorParked = false; }
}
