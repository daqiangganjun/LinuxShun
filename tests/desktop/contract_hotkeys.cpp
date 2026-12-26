// Hotkeys 的契约测试：替身和嵌套 KWin 里的 KGlobalAccel 跑同一份。服务重启后的恢复由 desktop_session 覆盖。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/kde/KGlobalAccelBus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QGuiApplication>
#include <QSignalSpy>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

class HotkeysContract : public QObject {
    Q_OBJECT
    const QKeySequence key{u"Meta+Ctrl+Alt+F9"_s}, other{u"Meta+Ctrl+Alt+F10"_s};
    static void component(const QString& name) { qApp->setProperty("hotkeyComponent", name); }
    static void holding(Hotkeys& hotkeys, const QKeySequence& key, const QKeySequence& other)
    {
        using Bound = Hotkeys::Bound;
        contract::backend(hotkeys);
        component(u"contract.first"_s);
        QCOMPARE(hotkeys.probe(key), Bound::Yes);
        QCOMPARE(hotkeys.bind(u"one"_s, u"One"_s, key), Bound::Yes);
        QCOMPARE(hotkeys.bind(u"one"_s, u"One"_s, key), Bound::Yes); // 重复绑定
        QCOMPARE(hotkeys.probe(key), Bound::Taken);
        component(u"contract.second"_s);
        QCOMPARE(hotkeys.bind(u"two"_s, u"Two"_s, key), Bound::Taken); // 占用时不抢
        component(u"contract.first"_s);
        QCOMPARE(hotkeys.bind(u"one"_s, u"One"_s, other), Bound::Yes); // 改键
        QCOMPARE(hotkeys.probe(key), Bound::Yes);
        hotkeys.unbind(u"one"_s);
        component(u"contract.second"_s);
        QCOMPARE(hotkeys.bind(u"two"_s, u"Two"_s, other), Bound::Yes); // 解绑后别人能用
        hotkeys.unbind(u"two"_s);
        QCOMPARE(hotkeys.probe(other), Bound::Yes);
    }
private slots:
    void fake()
    {
        fakes::FakeHotkeys hotkeys;
        contract::backend(hotkeys);
        QCOMPARE(hotkeys.bind(u"one"_s, u"One"_s, key), Hotkeys::Bound::Yes);
        QCOMPARE(hotkeys.bind(u"two"_s, u"Two"_s, key), Hotkeys::Bound::Taken);
        hotkeys.unbind(u"one"_s);
        QCOMPARE(hotkeys.bind(u"two"_s, u"Two"_s, key), Hotkeys::Bound::Yes);
    }
    void kde()
    {
        const auto hotkeys = makeKGlobalAccel();
        QVERIFY(hotkeys->support());
        holding(*hotkeys, key, other);
    }
    void triggersAndReportsChanges()
    {
        const auto hotkeys = makeKGlobalAccel();
        component(u"contract.first"_s);
        QCOMPARE(hotkeys->bind(u"press"_s, u"Press"_s, key), Hotkeys::Bound::Yes);
        QSignalSpy pressed(hotkeys.get(), &Hotkeys::activated);
        QSignalSpy assigned(hotkeys.get(), &Hotkeys::assigned);
        auto invoke = QDBusMessage::createMethodCall(u"org.kde.kglobalaccel"_s, u"/component/contract_first"_s,
                                                     u"org.kde.kglobalaccel.Component"_s, u"invokeShortcut"_s);
        invoke << u"press"_s;
        QVERIFY(QDBusConnection::sessionBus().call(invoke).type() == QDBusMessage::ReplyMessage);
        QTRY_COMPARE(pressed.size(), 1);
        QCOMPARE(pressed.at(0).at(0).toString(), u"press"_s);
        const auto holders = accel::holders(key);
        QVERIFY(holders && !holders->isEmpty());
        QCOMPARE(holders->first().component, u"contract.first"_s);
        QCOMPARE(holders->first().name, u"Press"_s);
        QVERIFY(accel::componentActive(u"contract.first"_s));
        const auto id = accel::actionId(u"contract.first"_s, u"press"_s, u"contract"_s, u"Press"_s);
        QVERIFY(accel::setForeignKeys(id, {other})); // 用户在系统设置里改键
        QTRY_COMPARE(assigned.size(), 1);
        QCOMPARE(assigned.at(0).at(0).toString(), u"press"_s);
        QCOMPARE(*accel::keys(id), accel::Keys{other});
        hotkeys->unbind(u"press"_s);
    }
    void bareModifier()
    {
        const auto hotkeys = makeKGlobalAccel();
        component(u"contract.first"_s);
        const QKeySequence control(Qt::Key_Control);
        QCOMPARE(hotkeys->bind(u"tap"_s, u"Tap"_s, control), Hotkeys::Bound::Yes);
        QCOMPARE(hotkeys->bind(u"tap"_s, u"Tap"_s, control), Hotkeys::Bound::Yes);
        hotkeys->unbind(u"tap"_s);
    }
    void missingService() { QVERIFY(contract::missingInChild()); }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("CONTRACT_MISSING")) return contract::missing([] { return makeKGlobalAccel(); });
    HotkeysContract test;
    return QTest::qExec(&test, argc, argv);
}
#include "contract_hotkeys.moc"
