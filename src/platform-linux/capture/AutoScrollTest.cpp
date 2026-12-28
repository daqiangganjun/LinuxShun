// 自动滚动引擎：每格实际滚得比估计少的程序（Kate 每格约 48 像素）也要一直滚到底。
#include "ScrollAutoEngine.h"

#include <QTest>

#include <cmath>

using namespace ws::capture;

class AutoScrollTest : public QObject {
    Q_OBJECT
private slots:
    void shortNotchesReachTheEnd_data()
    {
        QTest::addColumn<int>("notch");
        QTest::addColumn<int>("zone");
        QTest::newRow("48 px, 480 high") << 48 << 480;
        QTest::newRow("30 px, 480 high") << 30 << 480;
        QTest::newRow("48 px, 1200 high") << 48 << 1200;
        QTest::newRow("120 px, 480 high") << 120 << 480;
    }
    void shortNotchesReachTheEnd()
    {
        QFETCH(int, notch);
        QFETCH(int, zone);
        ScrollAutoEngine engine;
        qint64 now = 0, moved = 0, longest = 0;
        engine.begin(now, 1);
        constexpr double end = 2400;
        double target = 0, shown = 0;
        bool finished = false;
        while (now < 60'000 && !finished) {
            const auto command = engine.next(now, zone, shown > 0);
            switch (command.kind) {
            case ScrollAutoEngine::CommandKind::FinishAtEnd:
                finished = true;
                break;
            case ScrollAutoEngine::CommandKind::SendScroll:
                if (command.method == ScrollMethod::PostWheel) {
                    target = std::min(end, target + notch * command.amount);
                    engine.onScrollSent(now, {command.method, ScrollOk, 0}, command.amount, zone);
                } else {
                    engine.onScrollSent(now, {command.method, ScrollNoPattern, 0}, command.amount, zone);
                }
                break;
            default: {
                now += std::min(command.timeoutMs, 16);
                const double left = target - shown;
                if (left < 1) break;
                const int step = std::max(1, int(std::round(left * 0.35)));
                shown = std::min(target, shown + step);
                longest = std::max(longest, now - moved);
                moved = now;
                ScrollStitcher::Step frame;
                frame.state = ScrollStitcher::State::Appended;
                frame.dy = step;
                engine.onFrame(now, frame, true, zone);
            }
            }
        }
        QVERIFY2(finished, qPrintable(QStringLiteral("stopped at %1 px").arg(shown)));
        QCOMPARE(int(std::lround(shown)), int(end));
        QVERIFY2(longest < 1000, qPrintable(QStringLiteral("paused for %1 ms").arg(longest)));
    }
};

QTEST_GUILESS_MAIN(AutoScrollTest)
#include "AutoScrollTest.moc"
