// 选择机制：候选表、强制变量、none、替身。不需要任何桌面服务。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Report.h"

#include <QElapsedTimer>
#include <QJsonObject>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

class SelectContract : public QObject {
    Q_OBJECT
    template<class T> void everyCase(std::unique_ptr<Backend> fake)
    {
        QElapsedTimer timer;
        timer.start();
        inject<T>(nullptr);
        contract::backend(get<T>());
        QVERIFY2(timer.elapsed() < 500, T::kId);
        const auto none = T::none({State::Unsupported, "no-backend", u"x"_s});
        contract::backend(*none);
        QVERIFY(!none->support());
        contract::backend(*fake);
        QVERIFY(fake->support());
    }
    static QJsonObject row(const char* capability)
    {
        for (const auto& value : report())
            if (value.toObject()[u"capability"_s].toString() == QString::fromLatin1(capability)) return value.toObject();
        return {};
    }
private slots:
    void allCapabilities()
    {
        everyCase<Hotkeys>(std::make_unique<fakes::FakeHotkeys>());
        everyCase<ModifierKeys>(std::make_unique<fakes::FakeModifierKeys>());
        everyCase<WindowList>(std::make_unique<fakes::FakeWindowList>());
        everyCase<Pointer>(std::make_unique<fakes::FakePointer>());
        everyCase<Overlays>(std::make_unique<fakes::FakeOverlays>());
        everyCase<ScreenGrab>(std::make_unique<fakes::FakeScreenGrab>());
        everyCase<ScreenCast>(std::make_unique<fakes::FakeScreenCast>());
        everyCase<ClipboardControl>(std::make_unique<fakes::FakeClipboardControl>());
        everyCase<InputInjector>(std::make_unique<fakes::FakeInputInjector>());
        everyCase<Session>(std::make_unique<fakes::FakeSession>());
        everyCase<SecretStore>(std::make_unique<fakes::FakeSecretStore>());
        everyCase<ShellControls>(std::make_unique<fakes::FakeShellControls>());
        everyCase<FileManager>(std::make_unique<fakes::FakeFileManager>());
        QCOMPARE(report().size(), 13);
    }
    void forcedByEnvironment()
    {
        const auto fresh = [] {
            inject<Hotkeys>(nullptr); inject<ModifierKeys>(nullptr); inject<WindowList>(nullptr); inject<Pointer>(nullptr);
            inject<Overlays>(nullptr); inject<ScreenGrab>(nullptr); inject<ScreenCast>(nullptr); inject<ClipboardControl>(nullptr);
            inject<InputInjector>(nullptr); inject<Session>(nullptr); inject<SecretStore>(nullptr); inject<ShellControls>(nullptr);
            inject<FileManager>(nullptr);
        };
        qputenv("LINUXSHUN_BACKEND", "session:freedesktop,secrets:none,hotkeys:portal");
        fresh();
        QCOMPARE(row("session")[u"backend"_s].toString(), u"freedesktop"_s); // 不可用也不回退
        QCOMPARE(row("secrets")[u"code"_s].toString(), u"disabled"_s);
        QCOMPARE(row("hotkeys")[u"code"_s].toString(), u"unknown-backend"_s);
        qunsetenv("LINUXSHUN_BACKEND");
        qputenv("LINUXSHUN_DESKTOP", "none");
        fresh();
        for (const auto& value : report()) {
            QCOMPARE(value.toObject()[u"backend"_s].toString(), u"none"_s);
            QCOMPARE(value.toObject()[u"code"_s].toString(), u"disabled"_s);
        }
        qunsetenv("LINUXSHUN_DESKTOP");
        fresh();
    }
    void injected()
    {
        auto fake = std::make_unique<fakes::FakeSession>();
        auto* session = fake.get();
        inject<Session>(std::move(fake));
        QCOMPARE(&get<Session>(), static_cast<Session*>(session));
        inject<Session>(nullptr);
    }
};
QTEST_MAIN(SelectContract)
#include "contract_select.moc"
