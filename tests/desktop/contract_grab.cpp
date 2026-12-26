// ScreenGrab 的契约测试：替身和 KDE 后端跑同一份。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Select.h"

#include <QGuiApplication>
#include <QScreen>

using namespace ws::desktop;

class GrabContract : public QObject {
    Q_OBJECT
    static void exercise(ScreenGrab& grab)
    {
        const auto screens = QGuiApplication::screens();
        int calls = 0;
        QList<Shot> shots;
        Support result;
        grab.grab(screens, false, true, [&](QList<Shot> frames, Support support) {
            ++calls;
            shots = std::move(frames);
            result = std::move(support);
        });
        QTRY_COMPARE(calls, 1);
        QVERIFY2(result, qPrintable(result.reason));
        QCOMPARE(shots.size(), screens.size());
        for (qsizetype i = 0; i < shots.size(); ++i) {
            QCOMPARE(shots[i].screen.data(), screens[i]);
            QCOMPARE(shots[i].logical, screens[i]->geometry());
            QVERIFY(qAbs(shots[i].image.width() - shots[i].logical.width() * shots[i].scale) <= shots[i].scale + 1);
            QVERIFY(qAbs(shots[i].image.height() - shots[i].logical.height() * shots[i].scale) <= shots[i].scale + 1);
        }
    }
private slots:
    void bare() { contract::bare<ScreenGrab>(); }
    void kde()
    {
        CONTRACT_SERVICE_ONLY();
        const auto grab = ScreenGrab::candidates().front().make();
        contract::backend(*grab);
        QVERIFY(grab->support());
        exercise(*grab);
    }
    void fake()
    {
        CONTRACT_SERVICE_ONLY();
        fakes::FakeScreenGrab grab;
        for (auto* screen : QGuiApplication::screens()) {
            QImage image(screen->geometry().size(), QImage::Format_RGB32);
            grab.shots << Shot {screen, screen->geometry(), 1, image};
        }
        contract::backend(grab);
        exercise(grab);
    }
};
QTEST_MAIN(GrabContract)
#include "contract_grab.moc"
