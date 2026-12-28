// 统一键鼠授权的安全边界。后端与会话是替身；经管道的部分用真实的插件宿主和沙箱。
#include "PluginInput.h"

#include "Fakes.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <linux/input-event-codes.h>
#include <time.h>

using namespace Qt::StringLiterals;
using namespace ws;
using namespace ws::input;

namespace {
qint64 monotonic()
{
    timespec now {};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000000000LL + now.tv_nsec;
}

struct Device : fakes::FakeInputInjector {
    bool on = true, asking = false;
    int asked = 0;
    QList<qint64> times;
    desktop::Support support() const override
    {
        if (on) return fakes::ready();
        return {desktop::State::NeedsConsent, "consent", u"需要授权"_s};
    }
    bool busy() const override { return asking; }
    void enable(bool enabled) override
    {
        ++asked;
        calls << (enabled ? u"enable"_s : u"disable"_s);
        if (!enabled) on = false;
    }
    bool send(const QList<unsigned>& keys) override
    {
        times << monotonic();
        return fakes::FakeInputInjector::send(keys);
    }
    void grant() { on = true; emit supportChanged(); }
    void revoke(bool retrying = false) { on = false; emit failed(u"session closed"_s, u"没有授权"_s, retrying); }
    int buttons() const { return int(calls.filter(u"click "_s).size()); }
};

struct Session : fakes::FakeSession {
    bool front = true;
    bool active() const override { return front; }
    void switchTo(bool on) { front = on; emit activeChanged(on); }
};

QStringList logged;
void collect(QtMsgType, const QMessageLogContext&, const QString& text) { logged << text; }

void put(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) qFatal("Cannot write a test file");
}

Policy full(Access access = {true, true})
{
    Policy policy;
    policy.kinds = {true, true};
    policy.access = [access] { return access; };
    return policy;
}

QJsonObject op(const QString& name, QJsonObject more = {})
{
    more.insert(u"op"_s, name);
    return more;
}
QJsonObject press(bool down, int button = BTN_LEFT) { return op(u"button"_s, {{u"button"_s, button}, {u"down"_s, down}}); }
}

class InputTest : public QObject {
    Q_OBJECT
    struct Setup {
        QTemporaryDir folder;
        Device device;
        Session session;
        InputBroker broker {device, session, folder.path()};
        Setup() { broker.attach(u"a"_s, u"A"_s, 1, full()); broker.attach(u"b"_s, u"B"_s, 2, full()); }
    };

private slots:
    void sendsOnlyWhatWasAllowed()
    {
        Setup s;
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_LEFTCTRL, KEY_V}), QString());
        QCOMPARE(s.device.sent.size(), 1);
        QCOMPARE(s.broker.perform(u"nobody"_s, {KEY_A}), u"unknown-client"_s);
        s.broker.attach(u"keys"_s, u"K"_s, 3, full({true, false}));
        QCOMPARE(s.broker.perform(u"keys"_s, op(u"move"_s, {{u"dx"_s, 1}, {u"dy"_s, 1}})), u"not-allowed"_s);
        QCOMPARE(s.broker.perform(u"keys"_s, press(true)), u"not-allowed"_s);
        QCOMPARE(s.broker.perform(u"keys"_s, op(u"wheel"_s, {{u"ticks"_s, 1}})), u"not-allowed"_s);
        s.broker.attach(u"mouse"_s, u"M"_s, 4, full({false, true}));
        QCOMPARE(s.broker.perform(u"mouse"_s, {KEY_A}), u"not-allowed"_s);
        s.device.on = false;
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), u"not-connected"_s);
        QCOMPARE(s.device.asked, 0); // 发送从不弹授权
    }

    void repliesCarryNoInput()
    {
        Setup s;
        QJsonObject data;
        QCOMPARE(s.broker.perform(u"a"_s, op(u"state"_s), &data), QString());
        QCOMPARE(data.keys(), (QStringList {u"keyboard"_s, u"pointer"_s, u"reason"_s, u"state"_s}));
        for (const auto* name : {"keymap", "layout", "keys_held", "read", "strokes"})
            QCOMPARE(s.broker.perform(u"a"_s, op(QString::fromLatin1(name))), u"bad-request"_s);
    }

    void refusesWhileLockedOrAway()
    {
        Setup s;
        QCOMPARE(s.broker.perform(u"a"_s, press(true)), QString());
        s.session.lock(true);
        QCOMPARE(s.device.calls.last(), u"click %1 0 0"_s.arg(BTN_LEFT)); // 锁屏立刻松开
        QCOMPARE(s.broker.state(), u"locked"_s);
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), u"locked"_s);
        QVERIFY(s.broker.strokes(u"a"_s).isEmpty());
        s.session.lock(false);
        QCOMPARE(s.broker.perform(u"a"_s, press(true)), QString());
        s.session.switchTo(false);
        QCOMPARE(s.device.calls.last(), u"click %1 0 0"_s.arg(BTN_LEFT));
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), u"locked"_s);
        s.session.switchTo(true);
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), QString());
        QCOMPARE(s.broker.perform(u"a"_s, op(u"halt"_s)), QString()); // 紧急停用
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), u"halted"_s);
        QCOMPARE(s.broker.perform(u"a"_s, op(u"halt"_s, {{u"on"_s, false}})), QString());
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), QString());
    }

    void releasesWhatIsHeld_data()
    {
        QTest::addColumn<QString>("how");
        for (const auto* how : {"exit", "timeout", "halt", "release", "disallow", "disconnect"}) QTest::newRow(how) << QString::fromLatin1(how);
    }
    void releasesWhatIsHeld()
    {
        QFETCH(QString, how);
        Setup s;
        bool allowed = true;
        auto policy = full();
        policy.access = [&allowed] { return Access {allowed, allowed}; };
        policy.allow = [&allowed](bool on) { allowed = on; };
        s.broker.attach(u"a"_s, u"A"_s, 1, policy);
        s.broker.setHoldLimit(20);
        QCOMPARE(s.broker.perform(u"a"_s, press(true)), QString());
        QCOMPARE(s.device.buttons(), 1);
        if (how == u"exit") s.broker.detach(u"a"_s);
        else if (how == u"halt") s.broker.perform(u"a"_s, op(u"halt"_s));
        else if (how == u"release") s.broker.perform(u"a"_s, op(u"release"_s));
        else if (how == u"disallow") s.broker.setAllowed(u"a"_s, false);
        else if (how == u"disconnect") s.broker.disconnectInput();
        QTRY_COMPARE(s.device.buttons(), 2);
        QVERIFY(s.device.calls.filter(u"click "_s).last().endsWith(u" 0 0"_s));
    }

    void limitsLengthAndRate()
    {
        Setup s;
        QJsonArray nine;
        for (int i = 0; i < 9; ++i) nine.append(KEY_1 + i);
        const QList<QJsonObject> bad {
            op(u"keys"_s, {{u"keys"_s, nine}}), op(u"keys"_s, {{u"keys"_s, QJsonArray()}}),
            op(u"keys"_s, {{u"keys"_s, QJsonArray {BTN_LEFT}}}), op(u"keys"_s, {{u"keys"_s, QJsonArray {KEY_A, KEY_A}}}),
            op(u"keys"_s, {{u"keys"_s, QJsonArray {u"a"_s}}}), op(u"move"_s, {{u"dx"_s, 20000}, {u"dy"_s, 0}}),
            op(u"move"_s, {{u"dx"_s, 0.5}, {u"dy"_s, 0}}), op(u"wheel"_s, {{u"ticks"_s, 11}}),
            op(u"wheel"_s, {{u"ticks"_s, 0}}), press(true, BTN_TASK), op(u"text"_s, {{u"text"_s, u"rm -rf"_s}})};
        for (const auto& request : bad) QCOMPARE(s.broker.perform(u"a"_s, request), u"bad-request"_s);
        QVERIFY(s.device.sent.isEmpty() && s.device.calls.isEmpty());
        int sent = 0;
        while (sent < 1000 && s.broker.perform(u"a"_s, {KEY_A}).isEmpty()) ++sent;
        QVERIFY(sent >= InputBroker::kBurst && sent < InputBroker::kBurst + 100);
        QCOMPARE(s.broker.perform(u"a"_s, {KEY_A}), u"rate-limited"_s);
        QCOMPARE(s.broker.perform(u"b"_s, {KEY_A}), QString()); // 各算各的
    }

    void oneClientAtATime()
    {
        Setup s;
        QCOMPARE(s.broker.perform(u"a"_s, press(true)), QString());
        QCOMPARE(s.broker.perform(u"b"_s, {KEY_A}), u"occupied"_s);
        QCOMPARE(s.broker.perform(u"b"_s, op(u"move"_s, {{u"dx"_s, 1}, {u"dy"_s, 0}})), u"occupied"_s);
        QCOMPARE(s.broker.perform(u"b"_s, press(false)), u"not-held"_s); // 别人松不开
        s.broker.perform(u"b"_s, op(u"release"_s));
        QCOMPARE(s.device.buttons(), 1);
        QCOMPARE(s.broker.perform(u"a"_s, press(false)), QString());
        QCOMPARE(s.broker.perform(u"b"_s, {KEY_A}), u"occupied"_s); // 一串指针动作还没结束
        QTest::qWait(300);
        QCOMPARE(s.broker.perform(u"b"_s, {KEY_A}), QString());
    }

    void logNamesClientAndCountOnly()
    {
        logged.clear();
        const auto previous = qInstallMessageHandler(collect);
        {
            Setup s;
            s.broker.perform(u"a"_s, {KEY_SEMICOLON, KEY_F9});
            s.broker.perform(u"a"_s, op(u"move"_s, {{u"dx"_s, 4321}, {u"dy"_s, -1234}}));
            s.broker.perform(u"a"_s, op(u"keys"_s, {{u"keys"_s, u"secret"_s}}));
        }
        qInstallMessageHandler(previous);
        const auto text = logged.join(u'\n');
        QVERIFY2(text.contains(u"Input client a: 1 keyboard, 1 pointer, 1 refused"_s), qPrintable(text));
        for (const auto* secret : {"secret", "4321", "1234", "39", "67"}) QVERIFY2(!text.contains(QString::fromLatin1(secret)), secret);
    }

    void revocationIsToldOnce()
    {
        Setup s;
        s.device.on = false;
        QSignalSpy lost(&s.broker, &InputBroker::lost);
        s.broker.connectInput();
        s.device.revoke(); // 用户在授权窗口里点了拒绝
        QCOMPARE(lost.size(), 0);
        QCOMPARE(s.broker.state(), u"off"_s);
        s.broker.connectInput();
        s.device.grant();
        QCOMPARE(s.broker.state(), u"connected"_s);
        s.device.revoke(true); // 自动重连中
        QCOMPARE(lost.size(), 0);
        s.device.revoke();
        s.device.revoke();
        QCOMPARE(lost.size(), 1);
        QCOMPARE(s.broker.state(), u"lost"_s);
        const int asked = s.device.asked;
        s.broker.perform(u"a"_s, {KEY_A});
        QCOMPARE(s.device.asked, asked); // 不自动弹窗
    }

    void connectNeedsPermissionAndIsNotRepeated()
    {
        Setup s;
        s.device.on = false;
        s.broker.attach(u"none"_s, u"N"_s, 5, full({false, false}));
        QCOMPARE(s.broker.perform(u"none"_s, op(u"connect"_s)), u"not-allowed"_s);
        QCOMPARE(s.device.asked, 0);
        auto official = full();
        official.official = true;
        s.broker.attach(u"official"_s, u"O"_s, 6, official);
        s.broker.perform(u"official"_s, op(u"connect"_s));
        s.broker.perform(u"official"_s, op(u"connect"_s));
        QCOMPARE(s.device.asked, 1);
        // 非官方插件被拒绝后不能反复弹，也不能把设置窗口叫到面前。
        s.broker.setAskInterval(0);
        s.broker.perform(u"a"_s, op(u"connect"_s));
        s.broker.perform(u"a"_s, op(u"connect"_s));
        QCOMPARE(s.device.asked, 2);
        s.broker.perform(u"official"_s, op(u"connect"_s));
        QCOMPARE(s.device.asked, 3);
        QSignalSpy shown(&s.broker, &InputBroker::showRequested);
        QCOMPARE(s.broker.perform(u"a"_s, op(u"show"_s)), u"not-allowed"_s);
        QCOMPARE(s.broker.perform(u"official"_s, op(u"show"_s)), QString());
        QCOMPARE(shown.size(), 1);
    }

    void oldCredentialsGoAfterANewGrant()
    {
        QTemporaryDir folder;
        const QStringList old {u"paste.restore"_s, u"plugins/linuxshun.gestures.data/gestures.restore"_s,
            u"plugins/linuxshun.gestures.data/pointer.restore"_s, u"plugins/linuxshun.capture.data/scroll-input-token"_s};
        for (const auto& file : old) put(folder.filePath(file), "old");
        for (int run = 0; run < 2; ++run) { // 升级后只提示一次，不弹授权
            Device device;
            device.on = false;
            Session session;
            InputBroker broker(device, session, folder.path());
            QSignalSpy lost(&broker, &InputBroker::lost);
            broker.restore();
            QCOMPARE(lost.size(), run == 0 ? 1 : 0);
            QCOMPARE(device.asked, 0);
            for (const auto& file : old) QVERIFY(QFile::exists(folder.filePath(file)));
            if (run) {
                device.grant();
                for (const auto& file : old) QVERIFY(!QFile::exists(folder.filePath(file)));
            }
        }
    }

    // 没有总线名、套接字这类对外入口：代理只是进程内对象，插件只能经宿主给它开的管道。
    void opensNoEntry()
    {
        const auto sockets = [] {
            QStringList found;
            for (const auto& fd : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System | QDir::Dirs | QDir::NoDotAndDotDot))
                if (const auto target = QFile::symLinkTarget(u"/proc/self/fd/"_s + fd); target.contains(u"socket:"_s)) found << target;
            return found.size();
        };
        const auto before = sockets();
        Setup s;
        s.broker.restore();
        QCOMPARE(sockets(), before);
        const auto* meta = s.broker.metaObject();
        QCOMPARE(meta->indexOfClassInfo("D-Bus Interface"), -1);
    }

    // 经真实的宿主和插件进程：随包插件算官方；第三方在沙箱里，未声明或未同意都拒绝。
    void thirdPartyThroughThePipe()
    {
        QTemporaryDir work;
        const auto user = work.filePath(u"user"_s), bundled = work.filePath(u"bundled"_s);
        const auto plugin = [&](const QString& root, const QString& id, const QByteArray& permissions) {
            const auto dir = root + u'/' + id;
            put(dir + u"/plugin.json"_s, "{\"manifest\":1,\"id\":\"" + id.toUtf8() + "\",\"name\":\"Test\",\"version\":\"1.0.0\",\"runtime\":{\"mode\":"
                "\"resident\",\"program\":\"python\",\"script\":\"main.py\",\"timeoutMs\":20000},\"permissions\":[" + permissions + "],"
                "\"commands\":[{\"id\":\"main\",\"keyword\":\"probe\",\"title\":\"Probe\"}]}");
            put(dir + u"/main.py"_s, R"(import json, time, winshun
def query(q, p):
    if q.text == 'info':
        return [winshun.item('a', json.dumps(p.tool('desktop_info')))]
    if q.text == 'many':
        sent = []
        for i in range(150):
            sent.append(time.monotonic_ns())
            p.tool('input', op='keys', keys=[30])
            time.sleep(0.004)
        return [winshun.item('a', json.dumps(sent))]
    return [winshun.item('a', json.dumps(p.tool('input', **json.loads(q.text))))]
winshun.serve(query)
)");
            QFile sdk(QStringLiteral(PLUGIN_SDK));
            QVERIFY(sdk.open(QIODevice::ReadOnly));
            put(dir + u"/winshun.py"_s, sdk.readAll());
        };
        plugin(user, u"test.input"_s, "\"input:keyboard\"");
        plugin(user, u"test.silent"_s, "");
        plugin(user, u"test.info"_s, "\"system:info\"");
        plugin(user, u"linuxshun.fake"_s, "\"input:keyboard\""); // 冒充官方编号
        put(bundled + u"/linuxshun.demo/plugin.json"_s, "{\"manifest\":1,\"id\":\"linuxshun.demo\",\"name\":\"Demo\",\"version\":\"1.0.0\","
            "\"permissions\":[\"input:keyboard\"],\"commands\":[{\"id\":\"main\",\"keyword\":\"demo\",\"title\":\"Demo\","
            "\"run\":{\"type\":\"folder\",\"folder\":\"/tmp\"}}]}");

        plugin::Host::Options options;
        options.userPluginDir = user;
        options.bundledPluginDir = bundled;
        options.elevatedHost = false;
        plugin::Host host(options);
        Device device;
        Session session;
        InputBroker broker(device, session, work.path());
        QStringList confirmed;
        PluginInput::Environment environment;
        environment.confirmed = [&](const QString&) { return confirmed; };
        environment.settings = [](const QString&) { return QJsonObject(); };
        environment.language = [] { return u"zh"_s; };
        environment.file = work.filePath(u"input.ini"_s);
        PluginInput plugins(host, broker, environment);
        host.setAppTools({plugins.tool()});
        QVERIFY(!host.catalog().find(u"linuxshun.fake"_s)->trusted());
        QVERIFY(!host.catalog().find(u"linuxshun.fake"_s)->usable());

        QSignalSpy results(&host, &plugin::Host::results);
        quint64 query = 0;
        const auto ask = [&](const QString& id, const QString& text) {
            for (const auto& e : host.catalog().entries()) host.setEnabled(e.id, e.id == id);
            results.clear();
            host.query(u"probe "_s + text, Scope::All, ++query);
            if (!results.wait(15000)) return QByteArray();
            return results.first().at(3).value<plugin::Items>().first().title.toUtf8();
        };
        const auto keys = u"{\"op\":\"keys\",\"keys\":[30]}"_s;
        QVERIFY(ask(u"test.silent"_s, keys).contains("input:keyboard")); // 宿主按清单拒绝
        linuxfit::provider() = [](const QStringList&) { return QJsonObject {{u"arch"_s, u"test-arch"_s}}; };
        QVERIFY(ask(u"test.info"_s, u"info"_s).contains("test-arch"));
        QVERIFY(ask(u"test.silent"_s, u"info"_s).contains("system:info")); // 没声明就拿不到系统信息
        linuxfit::provider() = nullptr;
        QVERIFY(ask(u"test.input"_s, keys).contains("not-allowed")); // 声明了但用户没同意
        QVERIFY(device.sent.isEmpty());
        confirmed = {u"input:keyboard"_s};
        QVERIFY2(ask(u"test.input"_s, keys).contains("connected"), "consented third party");
        QCOMPARE(device.sent.size(), 1);
        QVERIFY(ask(u"test.input"_s, u"{\"op\":\"move\",\"dx\":1,\"dy\":1}"_s).contains("not-allowed")); // 没声明鼠标
        const auto clientOf = [&](const QString& id) {
            for (const auto& row : broker.clients())
                if (row.toMap().value(u"id"_s) == id) return row.toMap();
            return QVariantMap();
        };
        QVERIFY(!clientOf(u"test.input"_s).value(u"official"_s).toBool() && clientOf(u"test.input"_s).value(u"pid"_s).toUInt());
        broker.setAllowed(u"test.input"_s, false);
        QVERIFY(ask(u"test.input"_s, keys).contains("not-allowed"));

        // 随包的是官方插件，启用即视为同意；进程停掉后不再是使用者。
        confirmed.clear();
        plugins.attach(u"linuxshun.demo"_s, 7);
        QVERIFY(clientOf(u"linuxshun.demo"_s).value(u"official"_s).toBool());
        QCOMPARE(broker.perform(u"linuxshun.demo"_s, {KEY_A}), QString());
        broker.setAllowed(u"test.input"_s, true);
        confirmed = {u"input:keyboard"_s};
        host.setEnabled(u"test.input"_s, false);
        QTRY_VERIFY(clientOf(u"test.input"_s).isEmpty());

        device.sent.clear();
        device.times.clear();
        const auto sent = QJsonDocument::fromJson(ask(u"test.input"_s, u"many"_s)).array();
        QCOMPARE(sent.size(), 150);
        QCOMPARE(device.times.size(), 150);
        QList<double> delays;
        for (int i = 0; i < 150; ++i) delays << (device.times.at(i) - qint64(sent.at(i).toDouble())) / 1e6;
        std::ranges::sort(delays);
        qInfo("Pipe latency: median %.3f ms, p95 %.3f ms", delays.at(75), delays.at(142));
        QVERIFY(delays.at(142) < 3.0);
    }
};

QTEST_GUILESS_MAIN(InputTest)
#include "InputTest.moc"
