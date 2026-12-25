// 网络状态：替身 NetworkManager 放在私有总线上，不接触系统的那个。
#include "../../app/platform/NetworkNotifier.h"
#include "RemoteFs.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
const auto kService = u"org.freedesktop.NetworkManager"_s, kPath = u"/org/freedesktop/NetworkManager"_s;
}

class FakeManager final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager")
    Q_PROPERTY(uint Metered MEMBER metered)
public:
    uint metered = 4; // 猜测为否
    QDBusConnection bus = QDBusConnection::connectToBus(qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"), u"fake"_s);
    bool start()
    {
        return bus.registerObject(kPath, this, QDBusConnection::ExportAllProperties) && bus.registerService(kService);
    }
    void stop() { bus.unregisterService(kService); bus.unregisterObject(kPath); }
    void change(const QVariantMap& values)
    {
        auto signal = QDBusMessage::createSignal(kPath, u"org.freedesktop.DBus.Properties"_s, u"PropertiesChanged"_s);
        signal << kService << values << QStringList();
        bus.send(signal);
    }
};

class NetworkStateTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    QProcess m_daemon;

private slots:
    void initTestCase()
    {
        QFile config(m_home.filePath(u"bus.conf"_s));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("<busconfig><type>session</type><listen>unix:abstract=linuxshun-network-" + QByteArray::number(QCoreApplication::applicationPid())
            + "</listen><policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/>"
              "<allow own=\"*\"/></policy></busconfig>");
        config.close();
        m_daemon.start(u"dbus-daemon"_s, {u"--nofork"_s, u"--print-address=1"_s, u"--config-file="_s + config.fileName()});
        QVERIFY(m_daemon.waitForStarted() && m_daemon.waitForReadyRead(5000));
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_daemon.readLine().trimmed());
        qputenv("WINSHUN_NESTED", "1");
    }
    void cleanupTestCase()
    {
        m_daemon.terminate();
        QVERIFY(m_daemon.waitForFinished(3000));
    }

    void followsNetworkManager()
    {
        int changes = 0;
        FakeManager manager;
        {
            NetworkNotifier notifier([&] { ++changes; });
            QTest::qWait(200);
            QCOMPARE(changes, 0); // 没有 NetworkManager 也能启动，只是定时检查
            QCOMPARE(net::metered(), false);
            manager.metered = 1;
            QVERIFY(manager.start()); // 之后才启动
            QTRY_COMPARE(net::metered(), true);
            manager.change({{u"Metered"_s, 2u}});
            QTRY_COMPARE(net::metered(), false);
            QCOMPARE(changes, 0); // 计费方式变了不等于换了网络
            manager.change({{u"PrimaryConnection"_s, u"/1"_s}});
            QTRY_COMPARE(changes, 1);
            manager.change({{u"Connectivity"_s, 4u}, {u"Metered"_s, 3u}});
            QTRY_COMPARE(changes, 2);
            QCOMPARE(net::metered(), true);
            manager.change({{u"WirelessEnabled"_s, true}});
            manager.stop(); // 服务退出后回到定时检查，不再认为按流量计费
            QTRY_COMPARE(net::metered(), false);
            QCOMPARE(changes, 2);
            QVERIFY(manager.start());
            QTRY_COMPARE(net::metered(), true);
        }
        QCOMPARE(net::metered(), false); // 停止之后不留回调
        manager.change({{u"State"_s, 70u}});
        QTest::qWait(100);
        QCOMPARE(changes, 2);
    }
};
QTEST_GUILESS_MAIN(NetworkStateTest)
#include "NetworkStateTest.moc"
