#include "ScrollPortal.h"
#include "Desktop.h"
#include "ScrollInput.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>
#include "capture_keys.h"
#include <QDateTime>
#include <QDir>
#include <QCryptographicHash>
#include <condition_variable>
#include <mutex>
#include <cmath>

using namespace Qt::StringLiterals;
namespace ws::capture {
namespace {
const QString portal = qEnvironmentVariableIsSet("LINUXSHUN_NESTED")
    ? u"org.linuxshun.TestPortal"_s : u"org.freedesktop.portal.Desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
const QString desktop = u"/org/freedesktop/portal/desktop"_s;
const QString kwin = u"org.kde.KWin"_s;
const auto scripting = u"org.kde.kwin.Scripting"_s;
QString token() { return u"capture"_s + QUuid::createUuid().toString(QUuid::Id128); }

struct Pointer {
    QPoint pixels;
    QString window;
    bool clear = false;
    quint32 keys = 0;
    qint64 sampled = 0;
};
std::mutex state;
Pointer current;
QString target;
QString session;
std::condition_variable updated;
QString prefix;

bool unload(const QString& name)
{
    auto bus = QDBusConnection::sessionBus();
    auto invoke = [&](const QString& action) {
        auto request = QDBusMessage::createMethodCall(kwin, u"/Scripting"_s, scripting, action);
        return QDBusReply<bool>(bus.call(request << name, QDBus::Block, 750));
    };
    const auto active = invoke(u"isScriptLoaded"_s);
    if (active.isValid() && !active.value())
        return true;
    const auto removed = invoke(u"unloadScript"_s);
    if (removed.isValid() && removed.value())
        return true;
    qWarning() << "Could not unload capture script" << name;
    return false;
}

class PointerWatch final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.linuxshun.Pointer")
    const QString name;
    const QString object = u"/"_s + token();
    QDBusConnection bus = QDBusConnection::sessionBus();
    QString compositor;
    QTemporaryFile file;
    const bool guarded;
    wl_registry* registry = nullptr;
    org_kde_kwin_keystate* keys = nullptr;
    quint32 modifiers = 0;
    bool loaded = false;

    void listen()
    {
        static const org_kde_kwin_keystate_listener listener{
            [](void* data, auto*, uint32_t key, uint32_t value) {
                if (key < ORG_KDE_KWIN_KEYSTATE_KEY_ALT || key > ORG_KDE_KWIN_KEYSTATE_KEY_ALTGR)
                    return;
                auto* watch = static_cast<PointerWatch*>(data);
                if (value == ORG_KDE_KWIN_KEYSTATE_STATE_UNLOCKED)
                    watch->modifiers &= ~(1u << key);
                else
                    watch->modifiers |= 1u << key;
                if (watch->guarded) {
                    const std::lock_guard lock(state);
                    current.keys = watch->modifiers;
                }
            }
        };
        static const wl_registry_listener available{
            [](void* data, auto* reg, uint32_t id, const char* name, uint32_t version) {
                if (version < 5 || strcmp(name, org_kde_kwin_keystate_interface.name))
                    return;
                auto* watch = static_cast<PointerWatch*>(data);
                watch->keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(reg, id, &org_kde_kwin_keystate_interface, 5));
                org_kde_kwin_keystate_add_listener(watch->keys, &listener, watch);
                org_kde_kwin_keystate_fetchStates(watch->keys);
            }, [](void*, auto*, uint32_t) {}
        };
        if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
            registry = wl_display_get_registry(wayland->display());
            wl_registry_add_listener(registry, &available, this);
        }
    }
public:
    bool ready() const { return loaded; }
    bool held(int key) const { return modifiers & (1u << key); }
    QPoint positionPx;

    explicit PointerWatch(QObject* parent, QRect region = {}) : QObject(parent),
        name(prefix + (region.isEmpty() ? u"-line"_s : u"-scroll"_s)), guarded(!region.isEmpty())
    {
        if (!unload(name)) return;
        listen();
        compositor = bus.interface()->serviceOwner(kwin).value();
        if (compositor.isEmpty() || !bus.registerObject(object, this, QDBusConnection::ExportAllSlots))
            return;
        file.setFileTemplate(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/capture-XXXXXX.js"_s);
        if (!file.open())
            return;
        const auto out = nearest(currentOutputs(), region.center());
        const auto at = out.logical.topLeft() + (region.center() - out.pixels.topLeft()) / out.scale;
        // 只在自动滚动时比对选区中心、指针及前台窗。晾衣绳仅接收位置。
        const auto js = QString::fromLatin1(R"(
function topAt(x,y,initial) {
    const windows = workspace.stackingOrder;
    for (let i = windows.length-1; i >= 0; --i) {
        const w = windows[i], r = w.frameGeometry;
        if ((initial && w.pid === %6) || w.minimized || w.hidden || w.deleted || w.opacity === 0 || w.desktopWindow) continue;
        if (w.desktops.length && !w.desktops.includes(workspace.currentDesktop)) continue;
        if (x >= r.x && y >= r.y && x < r.x+r.width && y < r.y+r.height) return w;
    }
    return null;
}
const guard = %3;
const original = guard ? topAt(%4,%5,true) : null;
function update() {
    const p = workspace.cursorPos;
    const active = workspace.activeWindow;
    const w = guard ? topAt(p.x,p.y) : null;
    const clear = !!(w && w === original && w === topAt(%4,%5) && !w.deleted && w.pid !== %6 &&
                     (w === active || (active && active.pid === %6)));
    callDBus("%1", "%2", "org.linuxshun.Pointer", "position", Math.round(p.x), Math.round(p.y),
             w ? String(w.internalId) : "", clear, String(Date.now()));
}
workspace.cursorPosChanged.connect(update);
var check;
if (guard) {
    workspace.windowActivated.connect(update);
    check = new QTimer();
    check.interval = 25;
    check.timeout.connect(update);
    check.start();
}
update();
)").arg(bus.baseService(), object, guarded ? u"true"_s : u"false"_s)
    .arg(at.x()).arg(at.y()).arg(QCoreApplication::applicationPid()).toUtf8();
        if (file.write(js) != js.size() || !file.flush())
            return;
        auto load = QDBusMessage::createMethodCall(kwin, u"/Scripting"_s, scripting, u"loadScript"_s);
        load << file.fileName() << name;
        QDBusReply<int> id = bus.call(load, QDBus::Block, 750);
        if (!id.isValid() || id.value() < 0) {
            qWarning("KWin pointer tracking unavailable");
            unload(name);
            return;
        }
        auto run = QDBusMessage::createMethodCall(kwin, u"/Scripting/Script%1"_s.arg(id.value()), u"org.kde.kwin.Script"_s, u"run"_s);
        loaded = bus.call(run, QDBus::Block, 750).type() == QDBusMessage::ReplyMessage;
        if (!loaded) {
            qWarning("Could not start capture script");
            unload(name);
        }
    }
    ~PointerWatch() override
    {
        if (keys)
            org_kde_kwin_keystate_destroy(keys);
        if (registry)
            wl_registry_destroy(registry);
        if (!loaded)
            return;
        unload(name);
    }
public slots:
    void position(int x, int y, const QString& active, bool clear, const QString& sampled)
    {
        if (!calledFromDBus() || message().service() != compositor)
            return;
        const QPoint pos(x,y);
        for (const auto& o : currentOutputs()) {
            if (o.logical.contains(pos)) {
                positionPx = o.pixels.topLeft() + o.local(pos);
                if (guarded) {
                    const std::lock_guard lock(state);
                    current = {positionPx, active, clear && keys, modifiers, sampled.toLongLong()};
                    updated.notify_all();
                }
                break;
            }
        }
    }
};

QPointer<PointerWatch> watch, scrollWatch;
QSet<QObject*> users;
void track(QObject* user, bool on)
{
    if (on && !users.contains(user)) {
        users.insert(user);
        QObject::connect(user, &QObject::destroyed, qApp, [user] { track(user, false); });
        if (!watch)
            watch = new PointerWatch(qApp);
    } else if (!on && users.remove(user) && users.empty()) {
        delete watch.data();
    }
}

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
        const auto id = token();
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
        step(u"CreateSession"_s, {}, {{u"session_handle_token"_s, token()}});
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
        delete scrollWatch.data();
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
    prefix = u"linuxshun.capture."_s + QString::fromLatin1(QCryptographicHash::hash(
        QDir::cleanPath(folder).toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
    unload(prefix + u"-scroll"_s);
    unload(prefix + u"-line"_s);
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
    delete scrollWatch.data();
    const std::lock_guard lock(state);
    target.clear();
    current = {};
}
void begin(QObject* owner, const QRect& region)
{
    release();
    scrollWatch = new PointerWatch(owner, region);
}
bool authorized() { const std::lock_guard lock(state); return !session.isEmpty(); }
void ask(QObject* owner, const QRect&, std::function<void(bool)> done)
{
    pause();
    if (!scrollWatch || !scrollWatch->ready()) {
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
namespace ws::captureplugin {
void trackLine(QObject* user, bool on) { capture::track(user, on); }
QPoint linePointer()
{
    return capture::watch ? capture::watch->positionPx : QPoint();
}
bool lineModifier(bool shift)
{
    return capture::watch && capture::watch->held(shift ? ORG_KDE_KWIN_KEYSTATE_KEY_SHIFT : ORG_KDE_KWIN_KEYSTATE_KEY_CONTROL);
}
}
#include "ScrollPortal.moc"
