// Pointer 的契约测试：替身和 KDE 后端跑同一份。
#include "Contract.h"
#include "Fakes.h"
#include "FakeInput.h"
#include "desktop/Select.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QSignalSpy>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

namespace {
class Full : public QRasterWindow {
public:
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(QRect({}, size()), Qt::darkMagenta); }
};
bool loaded(const QString& name)
{
    auto request = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/Scripting"_s, u"org.kde.kwin.Scripting"_s,
                                                  u"isScriptLoaded"_s);
    return QDBusReply<bool>(QDBusConnection::sessionBus().call(request << name)).value();
}
}

class PointerContract : public QObject {
    Q_OBJECT
    template<class Move> static void exercise(Pointer& pointer, Move move)
    {
        QSignalSpy moved(&pointer, &Pointer::moved);
        move(QPoint(120, 130));
        QTRY_VERIFY(pointer.last().pos == QPoint(120, 130));
        QVERIFY(!moved.isEmpty());
    }
private slots:
    void bare() { contract::bare<Pointer>(); }
    void kde()
    {
        CONTRACT_SERVICE_ONLY();
        const auto pointer = Pointer::candidates().front().make();
        contract::backend(*pointer);
        QVERIFY(pointer->support());
        Full window;
        window.showFullScreen();
        QTRY_VERIFY(window.isExposed());
        contract::FakeInput input;
        QVERIFY(input.ready());
        QObject user;
        const auto name = u"linuxshun-contract-pointer"_s;
        user.setProperty("scriptName", name);
        pointer->track(&user, true);
        QVERIFY2(pointer->support(), "script");
        QVERIFY(loaded(name));
        exercise(*pointer, [&](QPoint at) { input.move(at.x(), at.y()); });
        QVERIFY(!pointer->last().window.isEmpty());
        QVERIFY(pointer->last().steadyMs > 0);
        pointer->guard(QPoint(200, 200));
        QVERIFY(loaded(name));
        input.move(210, 210);
        QTRY_COMPARE(pointer->last().pos, QPoint(210, 210));
        QVERIFY(!pointer->last().window.isEmpty());
        QVERIFY(pointer->last().atGuard.isEmpty()); // 本进程的窗口不作为滚动目标；正向路径见长截图测试
        pointer->track(&user, false);
        QVERIFY(!loaded(name));
        // 使用者销毁即退出。
        auto other = std::make_unique<QObject>();
        other->setProperty("scriptName", name);
        pointer->track(other.get(), true);
        QVERIFY(loaded(name));
        other.reset();
        QVERIFY(!loaded(name));
    }
    void fake()
    {
        CONTRACT_SERVICE_ONLY();
        fakes::FakePointer pointer;
        contract::backend(pointer);
        exercise(pointer, [&](QPoint at) {
            pointer.sample.pos = at;
            emit pointer.moved(pointer.sample);
        });
    }
};
QTEST_MAIN(PointerContract)
#include "contract_pointer.moc"
