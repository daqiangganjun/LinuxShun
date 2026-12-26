// Session 的契约测试。ScreenSaver 和 logind 是私有总线上的替身；空闲用嵌套合成器。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/common/Session.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QGuiApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

// 放在自己的线程里应答，被测代码的阻塞调用才不会和它互相等。
class FakeSaver : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.ScreenSaver")
public:
    std::atomic<bool> active {true};
    std::atomic<int> inhibited {0};
public slots:
    Q_SCRIPTABLE bool GetActive() { return active; }
    Q_SCRIPTABLE uint Inhibit(const QString&, const QString&) { ++inhibited; return 7; }
    Q_SCRIPTABLE void UnInhibit(uint cookie) { if (cookie == 7) --inhibited; }
};

class SessionContract : public QObject {
    Q_OBJECT
    QProcess m_daemon;
    QThread m_thread;
    FakeSaver m_saver;

    static void emitSignal(const QString& path, const QString& interface, const QString& name, const QVariantList& args)
    {
        auto signal = QDBusMessage::createSignal(path, interface, name);
        signal.setArguments(args);
        QVERIFY(QDBusConnection(u"fake"_s).send(signal));
    }
    static void lock(bool on) { emitSignal(u"/ScreenSaver"_s, u"org.freedesktop.ScreenSaver"_s, u"ActiveChanged"_s, {on}); }
    static void logind(const QString& name, const QVariantList& args)
    {
        emitSignal(u"/org/freedesktop/login1"_s, u"org.freedesktop.login1.Manager"_s, name, args);
    }
private slots:
    void initTestCase()
    {
        m_daemon.start(u"dbus-daemon"_s, {u"--session"_s, u"--nofork"_s, u"--print-address=1"_s,
            u"--address=unix:abstract=linuxshun-session-"_s + QString::number(QCoreApplication::applicationPid())});
        QVERIFY(m_daemon.waitForStarted() && m_daemon.waitForReadyRead(5000));
        // 第一次用会话总线之前换掉地址，替身和合成器自带的服务互不相干。
        qputenv("DBUS_SESSION_BUS_ADDRESS", m_daemon.readLine().trimmed());
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"fake"_s);
        m_saver.moveToThread(&m_thread);
        m_thread.start();
        QVERIFY(bus.registerService(u"org.freedesktop.ScreenSaver"_s));
        QVERIFY(bus.registerObject(u"/ScreenSaver"_s, &m_saver, QDBusConnection::ExportScriptableSlots
                                                                    | QDBusConnection::ExportAllSlots));
    }
    void cleanupTestCase()
    {
        m_thread.quit();
        m_thread.wait();
        m_daemon.terminate();
        m_daemon.waitForFinished();
    }
    void locking()
    {
        const auto session = makeSession({true});
        contract::backend(*session);
        QVERIFY(session->support());
        QVERIFY(session->features() & Session::Lock);
        QVERIFY(session->features() & Session::Sleep);
        QTRY_VERIFY(session->locked()); // 启动时已经锁着
        QSignalSpy locked(session.get(), &Session::lockedChanged);
        lock(false);
        QTRY_VERIFY(!session->locked());
        lock(false); // 重复的信号不再发出
        lock(true);
        QTRY_COMPARE(locked.size(), 2);
        QCOMPARE(locked.at(1).at(0).toBool(), true);
    }
    void sleepAndShutdown()
    {
        const auto session = makeSession({true});
        QSignalSpy sleeping(session.get(), &Session::sleeping);
        QSignalSpy shutting(session.get(), &Session::shuttingDown);
        QSignalSpy deactivated(session.get(), &Session::deactivated);
        logind(u"PrepareForSleep"_s, {true});
        logind(u"PrepareForSleep"_s, {false});
        logind(u"PrepareForShutdown"_s, {false});
        logind(u"PrepareForShutdown"_s, {true});
        emitSignal(u"/org/freedesktop/login1/session/_1"_s, u"org.freedesktop.login1.Session"_s, u"Lock"_s, {});
        QTRY_COMPARE(deactivated.size(), 1);
        QCOMPARE(sleeping.size(), 2);
        QCOMPARE(shutting.size(), 1);
    }
    void inhibitIsReleasedWithItsOwner()
    {
        const auto session = makeSession({true});
        auto owner = std::make_unique<QObject>();
        QVERIFY(session->inhibit(owner.get(), true));
        QCOMPARE(m_saver.inhibited.load(), 1);
        owner.reset();
        QTRY_COMPARE(m_saver.inhibited.load(), 0);
    }
    void idle()
    {
        const auto session = makeSession({true});
        if (!QTest::qWaitFor([&] { return bool(session->features() & Session::Idle); }, 1000))
            QSKIP("This compositor has no ext-idle-notify");
        auto owner = std::make_unique<QObject>(), gone = std::make_unique<QObject>();
        QList<bool> seen;
        int late = 0;
        session->watchIdle(gone.get(), 100, [&](bool) { ++late; });
        gone.reset();
        session->watchIdle(owner.get(), 200, [&](bool idle) { seen << idle; owner.reset(); }); // 回调里销毁自己
        QTRY_COMPARE_WITH_TIMEOUT(seen, QList<bool> {true}, 3000);
        QCOMPARE(late, 0);
    }
    void fakeFollowsTheSameRules()
    {
        fakes::FakeSession session;
        contract::backend(session);
        QSignalSpy locked(&session, &Session::lockedChanged);
        session.lock(true);
        session.lock(true);
        QCOMPARE(locked.size(), 1);
        QVERIFY(session.locked());
    }
};
QTEST_MAIN(SessionContract)
#include "contract_session.moc"
