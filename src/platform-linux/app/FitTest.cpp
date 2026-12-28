// 清单的 linux 字段、桌面信息、整体结论和接口确认的规则。
#include "Adaptation.h"
#include "Catalog.h"
#include "access/Registry.h"
#include "desktop/Info.h"
#include "plugins/DesktopFit.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
QJsonObject object(const char* json) { return QJsonDocument::fromJson(json).object(); }
bool write(const QString& file, const QByteArray& body)
{
    QDir().mkpath(QFileInfo(file).path());
    QFile out(file);
    return out.open(QIODevice::WriteOnly) && out.write(body) == body.size();
}
bool makePlugin(const QString& root, const QString& id, const QByteArray& more)
{
    return write(root + u'/' + id + u"/plugin.json"_s, "{\"manifest\":1,\"id\":\"" + id.toUtf8()
        + "\",\"version\":\"1.0.0\",\"name\":\"Demo\",\"commands\":[{\"id\":\"c\",\"keyword\":\"demo\",\"run\":{\"folder\":\"/x\"}}]" + more + "}");
}
}

class FitTest : public QObject {
    Q_OBJECT
private slots:
    void parsesAndRejects()
    {
        QString error;
        const auto good = linuxfit::parse(object(R"({"desktops":["kde"],"minDesktop":{"kde":"6.6"},"requires":["windows","hotkeys"]})"), &error);
        QVERIFY(good);
        QCOMPARE(good->needs, QStringList({u"windows"_s, u"hotkeys"_s}));
        QCOMPARE(linuxfit::scope(good), u"KDE"_s);
        QCOMPARE(linuxfit::scope({}), u"通用"_s);
        for (const char* bad : {R"({"desktops":"kde"})", R"({"desktops":[]})", R"({"desktops":["windows"]})", R"({"requires":["mouse"]})",
                 R"({"minDesktop":{"kde":"new"}})", R"({"minDesktop":{}})", R"({"desktops":["gnome"],"minDesktop":{"kde":"6.6"}})"}) {
            error.clear();
            QVERIFY2(!linuxfit::parse(object(bad), &error), bad);
            QVERIFY(!error.isEmpty());
        }
        const auto manifest = plugin::Manifest::parse(
            R"({"manifest":1,"id":"a.b","version":"1.0.0","name":"x","commands":[{"id":"c","run":{"folder":"/x"}}],"linux":{"desktops":1}})", &error);
        QVERIFY(!manifest && error.contains(u"linux.desktops"));
    }
    void saysWhyItCannotRun()
    {
        const auto facts = object(R"({"desktop":{"id":"kde","version":"6.5.4"},"capabilities":{"windows":{"state":"unsupported"},"grab":{"state":"needs-consent"}}})");
        const auto why = [&](const char* fit) { return linuxfit::problem(*linuxfit::parse(object(fit), nullptr), facts); };
        QCOMPARE(why(R"({"desktops":["kde"],"minDesktop":{"kde":"6.6"}})"), u"需要 KDE 6.6 或更新，当前是 6.5.4"_s);
        QVERIFY(why(R"({"desktops":["gnome"]})").contains(u"GNOME"));
        QVERIFY(why(R"({"requires":["windows"]})").contains(u"窗口列表"));
        QVERIFY(why(R"({"requires":["grab"],"minDesktop":{"kde":"6.5"}})").isEmpty());
        // 读不出桌面时不拦。
        QVERIFY(linuxfit::problem(*linuxfit::parse(object(R"({"desktops":["gnome"]})"), nullptr), {}).isEmpty());
    }
    void readsVersionsAndNothingPersonal()
    {
        QTemporaryDir root(QDir(QCoreApplication::applicationDirPath()).filePath(u"fit-XXXXXX"_s));
        QVERIFY(write(root.filePath(u"etc/os-release"_s), "ID=ubuntu\nVERSION_ID=\"26.04\"\n"));
        QVERIFY(write(root.filePath(u"usr/share/wayland-sessions/plasma.desktop"_s), "[Desktop Entry]\nX-KDE-PluginInfo-Version=6.6.7\n"));
        QVERIFY(write(root.filePath(u"usr/share/gnome/gnome-version.xml"_s), "<gnome-version><platform>50</platform><minor>1</minor></gnome-version>"));
        qputenv("XDG_CURRENT_DESKTOP", "KDE");
        qputenv("XDG_SESSION_TYPE", "wayland");
        auto facts = desktop::basics(root.path());
        QCOMPARE(facts[u"os"_s].toObject()[u"version"_s].toString(), u"26.04"_s);
        QCOMPARE(facts[u"desktop"_s].toObject()[u"version"_s].toString(), u"6.6.7"_s);
        QCOMPARE(facts[u"windowManager"_s].toObject()[u"name"_s].toString(), u"KWin"_s);
        QCOMPARE(facts[u"session"_s].toString(), u"wayland"_s);
        QCOMPARE(facts.keys(), QStringList({u"arch"_s, u"desktop"_s, u"fileManager"_s, u"kernel"_s, u"linuxshun"_s, u"os"_s,
            u"session"_s, u"windowManager"_s}));
        const auto text = QString::fromUtf8(QJsonDocument(facts).toJson());
        QVERIFY(!text.contains(QDir::homePath()) && !text.contains(QSysInfo::machineHostName()) && !text.contains(root.path()));
        qputenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME");
        facts = desktop::basics(root.path());
        QCOMPARE(facts[u"desktop"_s].toObject(), object(R"({"id":"gnome","version":"50.1"})"));
    }
    void judgesSupport()
    {
        const auto report = [](std::initializer_list<std::pair<const char*, const char*>> rows) {
            QJsonArray all;
            for (const auto& [id, state] : rows)
                all.append(QJsonObject {{u"capability"_s, QString::fromLatin1(id)}, {u"state"_s, QString::fromLatin1(state)}});
            return all;
        };
        QCOMPARE(Adaptation::judge(report({{"hotkeys", "ready"}, {"input", "needs-consent"}})).level, u"full"_s);
        QCOMPARE(Adaptation::judge(report({{"hotkeys", "ready"}, {"windows", "unsupported"}})).level, u"basic"_s);
        QCOMPARE(Adaptation::judge(report({{"hotkeys", "unsupported"}, {"clipboard", "failed"}, {"grab", "unsupported"}})).level, u"none"_s);
    }
    void holdsBackUnfitAndWidened()
    {
        linuxfit::provider() = [](const QStringList&) { return object(R"({"desktop":{"id":"gnome","version":"50"}})"); };
        QTemporaryDir dir(QDir(QCoreApplication::applicationDirPath()).filePath(u"fit-XXXXXX"_s));
        const QString user = dir.filePath(u"user"_s), bundled = dir.filePath(u"bundled"_s);
        QVERIFY(makePlugin(bundled, u"linuxshun.kde"_s, ",\"linux\":{\"desktops\":[\"kde\"]}"));
        QVERIFY(makePlugin(bundled, u"linuxshun.asks"_s, ",\"permissions\":[\"ui\",\"input:pointer\",\"system:info\"]"));
        QVERIFY(makePlugin(user, u"linuxshun.fake"_s, ""));
        plugin::Catalog catalog(user, bundled);
        catalog.scan();
        catalog.setEnabled(QSet<QString> {u"linuxshun.kde"_s, u"linuxshun.asks"_s, u"linuxshun.fake"_s});
        // 冒充官方编号的本地插件不算官方，也不运行。
        QVERIFY(catalog.find(u"linuxshun.fake") && !catalog.find(u"linuxshun.fake")->usable()
            && !catalog.find(u"linuxshun.fake")->trusted());
        QVERIFY(!catalog.enabled(u"linuxshun.kde"));
        catalog.setConfirmed({});
        QVERIFY(catalog.enabled(u"linuxshun.asks")); // 首次运行默认开启：没问过的照常运行
        catalog.setConfirmed({{u"linuxshun.asks"_s, {u"ui"_s}}});
        QVERIFY(!catalog.enabled(u"linuxshun.asks"));
        QCOMPARE(catalog.awaitingConsent(u"linuxshun.asks"), QStringList({u"input:pointer"_s, u"system:info"_s}));
        linuxfit::provider() = nullptr;
    }
    void registersEveryPermission()
    {
        plugin::Permissions all;
        all.flags = ~0u;
        QCOMPARE(all.names().size(), qsizetype(access::table().size()));
        for (const QString& name : all.names())
            QVERIFY2(access::find(*plugin::permissionFromName(name)), qPrintable(name));
    }
};

QTEST_GUILESS_MAIN(FitTest)
#include "FitTest.moc"
