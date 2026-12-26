// ModifierKeys 的契约测试：替身和 KDE 后端跑同一份，按键由 fake_input 注入嵌套合成器。
#include "Contract.h"
#include "Fakes.h"
#include "FakeInput.h"
#include "desktop/Select.h"

#include <QGuiApplication>
#include <QSignalSpy>
#include <linux/input-event-codes.h>

using namespace ws::desktop;

class ModifiersContract : public QObject {
    Q_OBJECT
    template<class Press> static void exercise(ModifierKeys& keys, Press press)
    {
        QSignalSpy edges(&keys, &ModifierKeys::edge);
        press(true);
        QTRY_COMPARE(edges.size(), 1);
        QCOMPARE(edges.at(0).at(0).value<Qt::Key>(), Qt::Key_Shift);
        QCOMPARE(edges.at(0).at(1).toBool(), true);
        QVERIFY(keys.held() & Qt::ShiftModifier);
        press(false);
        QTRY_COMPARE(edges.size(), 2);
        QCOMPARE(edges.at(1).at(1).toBool(), false);
        QVERIFY(edges.at(1).at(2).toULongLong() >= edges.at(0).at(2).toULongLong());
        QVERIFY(!(keys.held() & Qt::ShiftModifier));
    }
private slots:
    void bare() { contract::bare<ModifierKeys>(); }
    void kde()
    {
        CONTRACT_SERVICE_ONLY();
        const auto keys = ModifierKeys::candidates().front().make();
        contract::backend(*keys);
        QVERIFY(keys->support());
        contract::FakeInput input;
        QVERIFY(input.ready());
        exercise(*keys, [&](bool down) { input.key(KEY_LEFTSHIFT, down); });
    }
    void fake()
    {
        CONTRACT_SERVICE_ONLY();
        fakes::FakeModifierKeys keys;
        contract::backend(keys);
        quint64 time = 0;
        exercise(keys, [&](bool down) {
            keys.down = down ? Qt::ShiftModifier : Qt::NoModifier;
            emit keys.edge(Qt::Key_Shift, down, ++time);
        });
    }
};
QTEST_MAIN(ModifiersContract)
#include "contract_modifiers.moc"
