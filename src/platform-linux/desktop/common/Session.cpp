#include "Session.h"
#include "ext-idle.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QGuiApplication>
#include <QPointer>
#include <QSocketNotifier>
#include <QTimer>

#include <wayland-client.h>

#include <algorithm>
#include <cstdint>
#include <atomic>
#include <cstring>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto saver = u"org.freedesktop.ScreenSaver"_s;
// GNOME：锁屏状态在自己的服务名下，且没有 ext-idle-notify，空闲用 Mutter 的监视器。
const auto gnomeSaver = u"org.gnome.ScreenSaver"_s;
const auto mutter = u"org.gnome.Mutter.IdleMonitor"_s;
const auto mutterPath = u"/org/gnome/Mutter/IdleMonitor/Core"_s;
const auto login = u"org.freedesktop.login1"_s;
const auto loginPath = u"/org/freedesktop/login1"_s;
const auto manager = u"org.freedesktop.login1.Manager"_s;

class FreedesktopSession final : public Session {
    Q_OBJECT
public:
    explicit FreedesktopSession(SessionOptions options)
        : m_system(options.logindOnSessionBus ? QDBusConnection::sessionBus() : QDBusConnection::systemBus())
    {
        // 这里不许等应答：截图浮层在热键到首帧的路径上第一次用到本对象。
        auto bus = QDBusConnection::sessionBus();
        watchLogind(options);
        if (QGuiApplication::platformName() == u"wayland") connectWayland();
        if (!bus.isConnected()) {
            m_support = {State::Unsupported, "no-bus", u"没有会话总线。"_s};
            return;
        }
        // KDE 在两个路径上都发信号。
        for (const auto& path : {u"/ScreenSaver"_s, u"/org/freedesktop/ScreenSaver"_s})
            bus.connect(saver, path, saver, u"ActiveChanged"_s, this, SLOT(setLocked(bool)));
        bus.connect(gnomeSaver, u"/org/gnome/ScreenSaver"_s, gnomeSaver, u"ActiveChanged"_s, this, SLOT(setLocked(bool)));
        if (qgetenv("XDG_CURRENT_DESKTOP").split(':').contains("GNOME")) watchMutter();
        m_support = {State::Ready, "ok", {}};
        m_features = Lock | (m_sleep ? Sleep : 0);
        auto* query = new QDBusPendingCallWatcher(
            bus.asyncCall(QDBusMessage::createMethodCall(saver, u"/ScreenSaver"_s, saver, u"GetActive"_s), 2000), this);
        connect(query, &QDBusPendingCallWatcher::finished, this, [this, query] {
            const QDBusPendingReply<bool> reply = *query;
            query->deleteLater();
            if (!reply.isError()) {
                setLocked(reply.value());
            } else if (m_gnome) {
                queryGnomeLock();
            } else if (!m_sleep && !m_notifier) {
                m_support = {State::Failed, "no-service", u"没有找到锁屏、休眠或空闲通知服务。"_s};
                m_features = 0;
                emit supportChanged();
            }
        });
    }
    ~FreedesktopSession() override { disconnectWayland(); }

    const char* name() const override { return "freedesktop"; }
    Support support() const override { return m_support; }
    quint32 features() const override { return m_features | (idleReady() || m_mutter ? Idle : 0); }
    bool locked() const override { return m_locked; }
    bool active() const override { return m_active; }

    void watchIdle(QObject* owner, int ms, std::function<void(bool)> changed, bool inputOnly) override
    {
        auto watch = std::make_unique<Watch>(Watch {owner, ms, inputOnly, std::move(changed)});
        auto* const raw = watch.get();
        m_watches.push_back(std::move(watch));
        if (m_mutter) mutterAdd(raw, true);
        connect(owner, &QObject::destroyed, this, [this, raw] {
            const auto it = std::ranges::find(m_watches, raw, &std::unique_ptr<Watch>::get);
            if (it == m_watches.end()) return;
            drop(**it);
            mutterRemove((*it)->idleId);
            mutterRemove((*it)->activeId);
            m_watches.erase(it);
            if (m_display) wl_display_flush(m_display);
        });
        if (!m_display && QGuiApplication::platformName() == u"wayland") connectWayland();
        arm();
    }

    bool inhibit(QObject* owner, bool screen) override
    {
        if (screen) {
            auto bus = QDBusConnection::sessionBus();
            const auto path = m_gnome ? u"/org/freedesktop/ScreenSaver"_s : u"/ScreenSaver"_s;
            auto call = QDBusMessage::createMethodCall(saver, path, saver, u"Inhibit"_s);
            call << u"LinuxShun"_s << u"Keep awake"_s;
            const QDBusReply<uint> cookie = bus.call(call, QDBus::Block, 1000);
            if (!cookie.isValid()) return false;
            connect(owner, &QObject::destroyed, this, [path, value = cookie.value()] {
                auto release = QDBusMessage::createMethodCall(saver, path, saver, u"UnInhibit"_s);
                release << value;
                QDBusConnection::sessionBus().send(release);
            });
            return true;
        }
        auto call = QDBusMessage::createMethodCall(login, loginPath, manager, u"Inhibit"_s);
        call << u"sleep"_s << u"LinuxShun"_s << u"Keep awake"_s << u"block"_s;
        const QDBusReply<QDBusUnixFileDescriptor> held = m_system.call(call, QDBus::Block, 1000);
        if (!held.isValid()) return false;
        // 描述符关闭即释放，跟着这个连接对象走。
        connect(owner, &QObject::destroyed, this, [descriptor = held.value()] {});
        return true;
    }

private slots:
    void setLocked(bool on)
    {
        if (m_locked.exchange(on) != on) emit lockedChanged(on);
    }
    void lockRequested() { emit deactivated(); }
    void prepareForSleep(bool active) { emit sleeping(active); }
    void prepareForShutdown(bool active) { if (active) emit shuttingDown(); }
    void watchFired(uint id)
    {
        for (const auto& watch : m_watches) {
            if (watch->idleId == id) {
                if (std::exchange(watch->idle, true)) return;
                mutterAdd(watch.get(), false);
                return report(*watch, true);
            }
            if (watch->activeId == id) {
                watch->activeId = 0;
                watch->idle = false;
                return report(*watch, false);
            }
        }
    }
    void sessionChanged(const QString& interface, const QVariantMap& changes, const QStringList& invalid)
    {
        if (interface == u"org.freedesktop.login1.Session" && changes.contains(u"Active"_s))
            setActive(changes.value(u"Active"_s).toBool());
        if (interface == u"org.freedesktop.login1.Session" &&
            (!changes.value(u"Active"_s, true).toBool() || invalid.contains(u"Active"_s) || changes.value(u"LockedHint"_s).toBool()))
            emit deactivated();
    }

private:
    struct Watch {
        QPointer<QObject> owner;
        int ms;
        bool inputOnly;
        std::function<void(bool)> changed;
        ext_idle_notification_v1* notification = nullptr;
        bool idle = false;
        uint idleId = 0, activeId = 0; // Mutter 的监视编号
    };

    void watchMutter()
    {
        m_gnome = true;
        auto bus = QDBusConnection::sessionBus();
        bus.connect(mutter, mutterPath, mutter, u"WatchFired"_s, this, SLOT(watchFired(uint)));
        auto message = QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s,
                                                      u"org.freedesktop.DBus"_s, u"NameHasOwner"_s);
        message << mutter;
        auto* query = new QDBusPendingCallWatcher(bus.asyncCall(message, 2000), this);
        connect(query, &QDBusPendingCallWatcher::finished, this, [this, query] {
            const QDBusPendingReply<bool> reply = *query;
            query->deleteLater();
            if (reply.isError() || !reply.value()) return;
            m_mutter = true;
            for (const auto& watch : m_watches) mutterAdd(watch.get(), true);
            emit supportChanged();
        });
    }
    void mutterAdd(Watch* watch, bool idle)
    {
        auto message = QDBusMessage::createMethodCall(mutter, mutterPath, mutter,
                                                      idle ? u"AddIdleWatch"_s : u"AddUserActiveWatch"_s);
        if (idle) message << qulonglong(watch->ms);
        auto* query = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 2000), this);
        connect(query, &QDBusPendingCallWatcher::finished, this, [this, query, watch, owner = watch->owner, idle] {
            const QDBusPendingReply<uint> reply = *query;
            query->deleteLater();
            if (reply.isError()) return;
            const bool alive = owner && std::ranges::find(m_watches, watch, &std::unique_ptr<Watch>::get) != m_watches.end();
            if (!alive) return mutterRemove(reply.value());
            (idle ? watch->idleId : watch->activeId) = reply.value();
        });
    }
    static void mutterRemove(uint id)
    {
        if (!id) return;
        auto message = QDBusMessage::createMethodCall(mutter, mutterPath, mutter, u"RemoveWatch"_s);
        message << id;
        QDBusConnection::sessionBus().send(message);
    }
    void queryGnomeLock()
    {
        auto message = QDBusMessage::createMethodCall(gnomeSaver, u"/org/gnome/ScreenSaver"_s, gnomeSaver, u"GetActive"_s);
        auto* query = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 2000), this);
        connect(query, &QDBusPendingCallWatcher::finished, this, [this, query] {
            const QDBusPendingReply<bool> reply = *query;
            query->deleteLater();
            if (!reply.isError()) setLocked(reply.value());
        });
    }

    void setActive(bool on)
    {
        if (m_active != on) { m_active = on; emit activeChanged(on); }
    }
    void watchLogind(const SessionOptions& options)
    {
        const auto service = options.logindOnSessionBus ? QString() : login;
        m_sleep = m_system.connect(service, loginPath, manager, u"PrepareForSleep"_s, this, SLOT(prepareForSleep(bool)));
        m_system.connect(service, loginPath, manager, u"PrepareForShutdown"_s, this, SLOT(prepareForShutdown(bool)));
        m_system.connect(service, {}, u"org.freedesktop.login1.Session"_s, u"Lock"_s, this, SLOT(lockRequested()));
        auto message = QDBusMessage::createMethodCall(login, loginPath, manager, u"GetSession"_s);
        message << qEnvironmentVariable("XDG_SESSION_ID");
        auto* query = new QDBusPendingCallWatcher(m_system.asyncCall(message), this);
        connect(query, &QDBusPendingCallWatcher::finished, this, [this, query] {
            const QDBusPendingReply<QDBusObjectPath> reply = *query;
            query->deleteLater();
            if (!reply.isError())
                m_system.connect(login, reply.value().path(), u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s,
                                 this, SLOT(sessionChanged(QString,QVariantMap,QStringList)));
        });
    }

    bool idleReady() const { return m_seat && m_notifier; }

    static void global(void* data, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
    {
        auto& self = *static_cast<FreedesktopSession*>(data);
        const bool before = self.idleReady();
        if (!std::strcmp(name, wl_seat_interface.name) && !self.m_seat) {
            self.m_seatId = id;
            self.m_seat = static_cast<wl_seat*>(wl_registry_bind(registry, id, &wl_seat_interface, 1));
        }
        if (!std::strcmp(name, ext_idle_notifier_v1_interface.name) && !self.m_notifier) {
            self.m_notifierId = id;
            self.m_notifier = static_cast<ext_idle_notifier_v1*>(
                wl_registry_bind(registry, id, &ext_idle_notifier_v1_interface, std::min(2u, version)));
        }
        if (!before && self.idleReady()) {
            self.arm();
            emit self.supportChanged();
        }
    }
    static void globalRemoved(void* data, wl_registry*, uint32_t id)
    {
        auto& self = *static_cast<FreedesktopSession*>(data);
        if (id != self.m_seatId && id != self.m_notifierId) return;
        self.disarm();
        if (id == self.m_seatId && self.m_seat) wl_seat_destroy(std::exchange(self.m_seat, nullptr));
        if (id == self.m_notifierId && self.m_notifier) ext_idle_notifier_v1_destroy(std::exchange(self.m_notifier, nullptr));
        emit self.supportChanged();
    }

    void connectWayland()
    {
        m_display = wl_display_connect(nullptr);
        if (!m_display) {
            qWarning("Cannot connect to the Wayland idle notifier");
            retry(1000);
            return;
        }
        m_registry = wl_display_get_registry(m_display);
        static constexpr wl_registry_listener globals {global, globalRemoved};
        wl_registry_add_listener(m_registry, &globals, this);
        m_events = new QSocketNotifier(wl_display_get_fd(m_display), QSocketNotifier::Read, this);
        connect(m_events, &QSocketNotifier::activated, this, [this] {
            if (wl_display_dispatch(m_display) >= 0) {
                wl_display_flush(m_display);
                return;
            }
            disconnectWayland();
            emit supportChanged();
            retry(500);
        });
        wl_display_flush(m_display);
    }
    void retry(int ms)
    {
        QTimer::singleShot(ms, this, [this] {
            if (!m_display) connectWayland();
        });
    }
    void disconnectWayland()
    {
        if (!m_display) return;
        disarm();
        if (m_events) {
            m_events->setEnabled(false);
            std::exchange(m_events, nullptr)->deleteLater();
        }
        if (m_seat) wl_seat_destroy(std::exchange(m_seat, nullptr));
        if (m_notifier) ext_idle_notifier_v1_destroy(std::exchange(m_notifier, nullptr));
        wl_registry_destroy(std::exchange(m_registry, nullptr));
        wl_display_disconnect(std::exchange(m_display, nullptr));
        m_seatId = m_notifierId = 0;
    }
    void arm()
    {
        if (!idleReady()) return;
        static constexpr ext_idle_notification_v1_listener listener {
            [](void* p, ext_idle_notification_v1*) { report(*static_cast<Watch*>(p), true); },
            [](void* p, ext_idle_notification_v1*) { report(*static_cast<Watch*>(p), false); }};
        for (auto& watch : m_watches) {
            if (watch->notification) continue;
            watch->notification = watch->inputOnly && ext_idle_notifier_v1_get_version(m_notifier) >= 2
                ? ext_idle_notifier_v1_get_input_idle_notification(m_notifier, watch->ms, m_seat)
                : ext_idle_notifier_v1_get_idle_notification(m_notifier, watch->ms, m_seat);
            ext_idle_notification_v1_add_listener(watch->notification, &listener, watch.get());
        }
        wl_display_flush(m_display);
    }
    static void report(Watch& watch, bool idle)
    {
        watch.idle = idle;
        const auto changed = watch.changed; // 回调里可能销毁 owner，连带 watch
        changed(idle);
    }
    static void drop(Watch& watch)
    {
        if (watch.notification) ext_idle_notification_v1_destroy(std::exchange(watch.notification, nullptr));
    }
    void disarm()
    {
        QList<std::function<void(bool)>> awake;
        for (auto& watch : m_watches) {
            drop(*watch);
            if (std::exchange(watch->idle, false)) awake.append(watch->changed);
        }
        // 连接没了，不能让使用者一直以为还空闲着。
        for (const auto& changed : awake) changed(false);
    }

    QDBusConnection m_system;
    Support m_support;
    quint32 m_features = 0;
    std::atomic<bool> m_locked {false};
    bool m_active = true;
    bool m_sleep = false;
    bool m_gnome = false, m_mutter = false;
    wl_display* m_display = nullptr;
    wl_registry* m_registry = nullptr;
    wl_seat* m_seat = nullptr;
    ext_idle_notifier_v1* m_notifier = nullptr;
    uint32_t m_seatId = 0, m_notifierId = 0;
    QSocketNotifier* m_events = nullptr;
    std::vector<std::unique_ptr<Watch>> m_watches;
};
}

std::unique_ptr<Session> makeSession(SessionOptions options) { return std::make_unique<FreedesktopSession>(options); }
}
#include "Session.moc"
