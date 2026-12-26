// ShellControls 的契约测试。注销和亮度是私有总线上的替身，总览和熄屏用嵌套 KWin。
#include "Contract.h"
#include "Fakes.h"
#include "core/SystemCatalog.h"

#include <QDBusConnection>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

namespace ws::desktop {
std::unique_ptr<ShellControls> makePlasmaShell();
}

class FakeShutdown : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.Shutdown")
public:
    std::atomic<int> logouts {0};
public slots:
    Q_SCRIPTABLE void logout() { ++logouts; }
};

class FakeBrightness : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.Solid.PowerManagement.Actions.BrightnessControl")
public:
    std::atomic<int> level {50};
public slots:
    Q_SCRIPTABLE int brightness() { return level; }
    Q_SCRIPTABLE int brightnessMax() { return 200; }
    Q_SCRIPTABLE void setBrightness(int value) { level = value; }
};

class ShellContract : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    QThread m_thread;
    FakeShutdown m_shutdown;
    FakeBrightness m_brightness;

    static void write(const QString& path, const QByteArray& data)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
    }
private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", (m_home.path() + u"/config"_s).toUtf8());
        qputenv("XDG_DATA_HOME", (m_home.path() + u"/data"_s).toUtf8());
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"fake"_s);
        m_shutdown.moveToThread(&m_thread);
        m_brightness.moveToThread(&m_thread);
        m_thread.start();
        const auto export_ = QDBusConnection::ExportScriptableSlots | QDBusConnection::ExportAllSlots;
        QVERIFY(bus.registerService(u"org.kde.Shutdown"_s));
        QVERIFY(bus.registerObject(u"/Shutdown"_s, &m_shutdown, export_));
        QVERIFY(bus.registerService(u"org.kde.Solid.PowerManagement"_s));
        QVERIFY(bus.registerObject(u"/org/kde/Solid/PowerManagement/Actions/BrightnessControl"_s, &m_brightness, export_));
        write(m_home.path() + u"/config/kdeglobals"_s, "[Colors:Window]\nBackgroundNormal=20,20,20\n");
        write(m_home.path() + u"/data/applications/kcm_contract.desktop"_s,
              "[Desktop Entry]\nType=Application\nName=Contract page\nExec=systemsettings kcm_contract\n");
        write(m_home.path() + u"/data/applications/kcm_other.desktop"_s,
              "[Desktop Entry]\nType=Application\nName=Other\nExec=rm -rf kcm_other\n");
    }
    void cleanupTestCase()
    {
        m_thread.quit();
        m_thread.wait();
    }
    void fake()
    {
        fakes::FakeShellControls shell;
        contract::backend(shell);
        QVERIFY(shell.can(ShellControls::Action::LogOut));
        QVERIFY(shell.run(ShellControls::Action::LogOut));
        QVERIFY(shell.setDark(true));
        QVERIFY(shell.dark().value_or(false));
    }
    void actions()
    {
        const auto shell = makePlasmaShell();
        contract::backend(*shell);
        QVERIFY(shell->support());
        using Action = ShellControls::Action;
        QVERIFY(shell->can(Action::LogOut));
        QVERIFY(shell->run(Action::LogOut));
        QCOMPARE(m_shutdown.logouts.load(), 1);
        QVERIFY(shell->can(Action::Overview));
        QVERIFY(shell->run(Action::Overview));
        QVERIFY(shell->run(Action::Overview)); // 收起
        const auto screen = shell->can(Action::ScreenOff);
        if (screen) qInfo("Screen off: %d", shell->run(Action::ScreenOff));
        else QVERIFY(!screen.reason.isEmpty());
    }
    void brightness()
    {
        const auto shell = makePlasmaShell();
        QVERIFY(shell->changeBrightness(10));
        QCOMPARE(m_brightness.level.load(), 70);
        QVERIFY(shell->changeBrightness(-100));
        QCOMPARE(m_brightness.level.load(), 0);
    }
    void colors()
    {
        const auto shell = makePlasmaShell();
        if (!shell->dark()) QSKIP("plasma-apply-colorscheme is not installed");
        QVERIFY(*shell->dark());
        QSignalSpy changed(shell.get(), &ShellControls::darkChanged);
        write(m_home.path() + u"/config/kdeglobals"_s, "[Colors:Window]\nBackgroundNormal=240,240,240\n");
        QTRY_VERIFY(changed.size() > 0);
        QVERIFY(!*shell->dark());
    }
    void settingsPages()
    {
        const auto shell = makePlasmaShell();
        std::vector<ws::PlaceInfo> places;
        shell->settings(places, {});
        const auto page = std::ranges::find_if(places, [](const auto& p) { return p.key == u"kde/kcm_contract"; });
        QVERIFY(page != places.end());
        QCOMPARE(shell->settingsCommand(page->command), (QStringList{u"systemsettings"_s, u"kcm_contract"_s}));
        QVERIFY(std::ranges::none_of(places, [](const auto& p) { return p.key == u"kde/kcm_other"; }));
        QVERIFY(shell->settingsCommand(u"systemsettings kcm_a; rm"_s).isEmpty());
        QVERIFY(shell->settingsCommand(u"sh -c x"_s).isEmpty());
    }
    void missingService() { QVERIFY(contract::missingInChild()); }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("CONTRACT_MISSING")) return contract::missing([] { return makePlasmaShell(); });
    ShellContract test;
    return QTest::qExec(&test, argc, argv);
}
#include "contract_shell.moc"
