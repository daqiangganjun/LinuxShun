// 经注入的 KWin 脚本取指针位置与其下窗口。
#include "PointerWatch.h"
#include "Desktop.h"
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QGuiApplication>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>
#include "capture_keys.h"

using namespace Qt::StringLiterals;
namespace ws::capture {
QString portalToken() { return u"capture"_s + QUuid::createUuid().toString(QUuid::Id128); }
namespace pointerwatch {
std::mutex state;
Sample current;
std::condition_variable updated;
}
namespace {
using namespace pointerwatch;
const QString kwin = u"org.kde.KWin"_s;
const auto scripting = u"org.kde.kwin.Scripting"_s;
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
    const QString object = u"/"_s + portalToken();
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
}

namespace pointerwatch {
void initialize(const QString& folder)
{
    prefix = u"linuxshun.capture."_s + QString::fromLatin1(QCryptographicHash::hash(
        QDir::cleanPath(folder).toUtf8(), QCryptographicHash::Sha256).toHex().left(20));
    unload(prefix + u"-scroll"_s);
    unload(prefix + u"-line"_s);
}
void watchRegion(QObject* owner, const QRect& region) { scrollWatch = new PointerWatch(owner, region); }
void unwatchRegion() { delete scrollWatch.data(); }
bool ready() { return scrollWatch && scrollWatch->ready(); }
}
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
#include "PointerWatch.moc"
