// Overlays 的契约测试。layer 与 xdg 跑同一份；替身另跑。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Select.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QScreen>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

class OverlaysContract : public QObject {
    Q_OBJECT
    // 显示、取焦、输入，另一个窗口拿走焦点后能看出失焦。
    static void focusRules(Overlays& overlays)
    {
        QQuickWindow window;
        window.resize(300, 120);
        const bool layer = overlays.features() & Overlays::Position;
        window.setProperty("layerWindow", layer);
        overlays.change(&window, [](Role& role) {
            role.scope = u"linuxshun-contract"_s;
            role.level = Role::Top;
            role.keys = Role::Exclusive;
            role.offset = {40, 60};
            role.size = {300, 120};
        }, QGuiApplication::primaryScreen());
        QCOMPARE(overlays.offset(&window), QPoint(40, 60));
        QCOMPARE(overlays.role(&window).keys, Role::Exclusive);
        bool shown = false;
        overlays.takeFocus(&window, {}, [&](bool ok) { shown = ok; });
        window.show();
        QTRY_VERIFY_WITH_TIMEOUT(shown, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(window.property("receivedFocus").toBool() && window.isActive(), 3000);
        QCOMPARE(overlays.focusLosing(&window), quint64(0));
        window.hide();
        overlays.focusHidden(&window); // 主程序在隐藏时调用
        QTRY_VERIFY(!window.property("receivedFocus").toBool());
    }
private slots:
    void selected()
    {
        auto& overlays = get<Overlays>();
        contract::backend(overlays);
        QVERIFY(overlays.support());
        QCOMPARE(QByteArray(overlays.name()), QByteArray("layer"));
        overlays.watchWorkArea(QGuiApplication::primaryScreen());
        overlays.settle();
        QVERIFY(!overlays.workArea(QGuiApplication::primaryScreen()).isEmpty());
        QVERIFY(overlays.activeScreen());
        focusRules(overlays);
    }
    void bottomAnchorKeepsItsMargin()
    {
        QWindow window;
        get<Overlays>().change(&window, [](Role& role) {
            role.anchors = Qt::BottomEdge;
            role.offset = {0, 48};
        });
        QCOMPARE(get<Overlays>().offset(&window), QPoint(0, 48));
    }
    void plainWindowFallback()
    {
        inject<Overlays>(nullptr);
        qputenv("LINUXSHUN_BACKEND", "overlays:xdg");
        auto& overlays = get<Overlays>();
        contract::backend(overlays);
        QVERIFY(overlays.support());
        QVERIFY(!(overlays.features() & Overlays::Position));
        QVERIFY(!overlays.drag());
        focusRules(overlays);
        qunsetenv("LINUXSHUN_BACKEND");
        inject<Overlays>(nullptr);
    }
    void noCompositorProtocolIsReportedQuickly()
    {
        QElapsedTimer timer;
        timer.start();
        const auto none = Overlays::none({State::Unsupported, "no-backend", u"x"_s});
        contract::backend(*none);
        QVERIFY(timer.elapsed() < 100);
        QVERIFY(!none->support());
    }
    void fakeFollowsTheSameRules()
    {
        fakes::FakeOverlays fake;
        contract::backend(fake);
        QWindow window;
        fake.change(&window, [](Role& role) { role.offset = {1, 2}; });
        QCOMPARE(fake.offset(&window), QPoint(1, 2));
    }
};
QTEST_MAIN(OverlaysContract)
#include "contract_overlays.moc"
