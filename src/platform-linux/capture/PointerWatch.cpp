// 经注入的 KWin 脚本取指针位置与其下窗口。
#include "PointerWatch.h"
#include "Desktop.h"
#include "desktop/Select.h"
#include "desktop/kde/KWinPointer.h"
#include "desktop/kde/KeyState.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QPointer>
#include <QSet>
#include <QtGui/qguiapplication_platform.h>
#include <chrono>
#include <wayland-client.h>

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
QString prefix;

class PointerWatch final : public QObject {
    // 脚本回报与本对象同生命周期，先于连接销毁。
    std::unique_ptr<desktop::Pointer> pointer = desktop::detail::choose<desktop::Pointer>();
    const bool guarded;
    wl_registry* registry = nullptr;
    org_kde_kwin_keystate* keys = nullptr;
    quint32 modifiers = 0;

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
                auto* watch = static_cast<PointerWatch*>(data);
                if (!watch->keys) watch->keys = desktop::kde::bindKeyState(reg, id, name, version, listener, watch);
            }, [](void*, auto*, uint32_t) {}
        };
        if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
            registry = wl_display_get_registry(wayland->display());
            wl_registry_add_listener(registry, &available, this);
        }
    }
    void position(const desktop::Pointer::Sample& sample)
    {
        for (const auto& o : currentOutputs()) {
            if (!o.logical.contains(sample.pos))
                continue;
            positionPx = o.pixels.topLeft() + o.local(sample.pos);
            if (guarded) {
                // ScrollPortal 按墙上时间比较新旧。
                const auto sampled = QDateTime::currentMSecsSinceEpoch()
                    - (std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch()).count() - qint64(sample.steadyMs));
                const std::lock_guard lock(state);
                current = {positionPx, QString::fromLatin1(sample.window),
                           !sample.atGuard.isEmpty() && keys, modifiers, sampled};
                updated.notify_all();
            }
            break;
        }
    }
public:
    bool ready() const { return pointer->support().state == desktop::State::Ready; }
    bool held(int key) const { return modifiers & (1u << key); }
    QPoint positionPx;

    explicit PointerWatch(QObject* parent, QRect region = {}) : QObject(parent), guarded(!region.isEmpty())
    {
        setProperty("scriptName", prefix + (guarded ? u"-scroll"_s : u"-line"_s));
        listen();
        connect(pointer.get(), &desktop::Pointer::moved, this, &PointerWatch::position);
        if (guarded) {
            const auto out = nearest(currentOutputs(), region.center());
            const auto at = out.logical.topLeft() + (region.center() - out.pixels.topLeft()) / out.scale;
            pointer->guard(at);
        }
        pointer->track(this, true);
    }
    ~PointerWatch() override
    {
        if (keys)
            org_kde_kwin_keystate_destroy(keys);
        if (registry)
            wl_registry_destroy(registry);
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
    desktop::kde::unloadScript(prefix + u"-scroll"_s);
    desktop::kde::unloadScript(prefix + u"-line"_s);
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
