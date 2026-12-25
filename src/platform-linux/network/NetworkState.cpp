// 上游 NetworkNotifier 的 Linux 实现。优先听 NetworkManager，没有时定时比较本机地址。
#include "../../app/platform/NetworkNotifier.h"
#include "RemoteFs.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QNetworkInterface>
#include <QTimer>

namespace ws {
using namespace Qt::StringLiterals;

namespace {
constexpr int kPollMs = 15'000;
const auto manager = u"org.freedesktop.NetworkManager"_s;
const auto managerPath = u"/org/freedesktop/NetworkManager"_s;

class NetworkState final : public QObject {
    Q_OBJECT
public:
    explicit NetworkState(std::function<void()> changed) : m_changed(std::move(changed))
    {
        // 隔离测试里没有系统总线，替身放在会话总线上。
        auto bus = qEnvironmentVariableIsSet("WINSHUN_NESTED") ? QDBusConnection::sessionBus() : QDBusConnection::systemBus();
        bus.connect(manager, managerPath, u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s, this,
            SLOT(propertiesChanged(QString,QVariantMap,QStringList)));
        auto* const watcher = new QDBusServiceWatcher(manager, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this, bus] { useManager(bus); });
        connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { usePolling(); });
        connect(&m_poll, &QTimer::timeout, this, [this] {
            if (auto now = addresses(); now != m_addresses) {
                m_addresses = std::move(now);
                m_changed();
            }
        });
        usePolling();
        useManager(bus);
        net::setMeteredProbe([metered = m_metered] { return metered->load(); });
    }
    ~NetworkState() override { net::setMeteredProbe({}); }

private slots:
    void propertiesChanged(const QString& interface, const QVariantMap& values, const QStringList&)
    {
        if (interface != manager) return;
        if (const auto it = values.find(u"Metered"_s); it != values.end()) setMetered(*it);
        // Strength 之类的频繁变化不在这个对象上，这里只认连接本身的变化。
        for (const auto& name : {u"State"_s, u"Connectivity"_s, u"PrimaryConnection"_s, u"ActiveConnections"_s, u"NetworkingEnabled"_s})
            if (values.contains(name)) { m_changed(); return; }
    }

private:
    static QStringList addresses()
    {
        QStringList list;
        for (const auto& interface : QNetworkInterface::allInterfaces()) {
            if (!(interface.flags() & QNetworkInterface::IsUp) || (interface.flags() & QNetworkInterface::IsLoopBack)) continue;
            for (const auto& entry : interface.addressEntries()) list << interface.name() + u' ' + entry.ip().toString();
        }
        list.sort();
        return list;
    }
    void setMetered(const QVariant& value)
    {
        const auto kind = value.toUInt(); // 1：是，3：猜测为是
        m_metered->store(kind == 1 || kind == 3);
    }
    void usePolling()
    {
        m_metered->store(false);
        m_addresses = addresses();
        m_poll.start(kPollMs);
    }
    void useManager(QDBusConnection bus)
    {
        auto ask = QDBusMessage::createMethodCall(manager, managerPath, u"org.freedesktop.DBus.Properties"_s, u"Get"_s);
        ask << manager << u"Metered"_s;
        ask.setAutoStartService(false);
        auto* const pending = new QDBusPendingCallWatcher(bus.asyncCall(ask), this);
        connect(pending, &QDBusPendingCallWatcher::finished, this, [this, pending] {
            pending->deleteLater();
            const QDBusPendingReply<QDBusVariant> reply = *pending;
            if (reply.isError()) return; // 没有 NetworkManager：继续定时检查
            m_poll.stop();
            setMetered(reply.value().variant());
        });
    }

    std::function<void()> m_changed;
    std::shared_ptr<std::atomic<bool>> m_metered = std::make_shared<std::atomic<bool>>(false);
    QTimer m_poll;
    QStringList m_addresses;
};
}

NetworkNotifier::NetworkNotifier(std::function<void()> changed)
    : m_interfaces(new NetworkState(std::move(changed)))
{
}
NetworkNotifier::~NetworkNotifier() { delete static_cast<NetworkState*>(m_interfaces); }
}
#include "NetworkState.moc"
