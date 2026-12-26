// 装在用户目录里的官方插件：免沙箱只认签名列表里的逐文件哈希；下载、离线、中断、哈希不符用本机 HTTP 服务代替 GitHub。
#include "BundledPlugins.h"
#include "Catalog.h"
#include "Gallery.h"
#include "IndexSignature.h"
#include "Install.h"
#include "PluginNetwork.h"
#include "Updates.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ws::plugin;

namespace {

bool run(const QString& program, const QStringList& args)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(program, args);
    return process.waitForFinished(20000) && process.exitStatus() == QProcess::NormalExit && !process.exitCode();
}

QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

// 按路径给出文件；cut 让下一个包下到一半断开。
struct Server : QTcpServer {
    QString root;
    bool cut = false, damage = false;
    Server()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto* socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto path = QString::fromUtf8(socket->readAll().split(' ').value(1));
                auto body = read(root + u'/' + path.section(u'/', -1));
                const bool package = path.endsWith(u".wsplugin");
                if (package && damage) body[body.size() / 2] = char(body[body.size() / 2] ^ 1);
                const auto head = body.isEmpty() ? QByteArray("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n")
                    : "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
                socket->write(head + "Connection: close\r\n\r\n" + (package && cut ? body.left(body.size() / 2) : body));
                socket->disconnectFromHost();
            });
        });
    }
};

class OfficialTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_work;
    Server m_server;
    QString m_user, m_bundled, m_key;

    QString at(const QString& name) const { return m_work.filePath(name); }
    QString pack(const QString& version) const { return at(version + u"/linuxshun.demo-"_s + version + u".wsplugin"_s); }
    QString installed() const { return m_user + u"/linuxshun.demo"_s; }
    QString entryFile() const
    {
        return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/applications/org.linuxshun.demo.desktop"_s;
    }

    Entry scanned(const QString& id = u"linuxshun.demo"_s)
    {
        Catalog catalog(m_user, m_bundled);
        catalog.scan();
        const auto* entry = catalog.find(id);
        return entry ? *entry : Entry {};
    }

    // 空为成功，否则是拒绝的原因。
    QString install(const QString& package)
    {
        auto candidate = install::inspect(package);
        if (!candidate) return u"missing"_s;
        if (!candidate->manifest) return candidate->error;
        QString error;
        if (install::place(*candidate, m_user, &error).isEmpty()) return error;
        install::discard(*candidate);
        return {};
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_work.isValid());
        qputenv("XDG_DATA_HOME", at(u"data"_s).toUtf8());
        m_user = at(u"user"_s);
        m_bundled = at(u"bundled"_s);
        m_key = at(u"key.pem"_s);
        QVERIFY(run(u"openssl"_s, {u"genpkey"_s, u"-quiet"_s, u"-algorithm"_s, u"EC"_s, u"-pkeyopt"_s, u"ec_paramgen_curve:P-256"_s,
            u"-out"_s, m_key}));
        const auto der = at(u"key.der"_s);
        QVERIFY(run(u"openssl"_s, {u"pkey"_s, u"-in"_s, m_key, u"-pubout"_s, u"-outform"_s, u"DER"_s, u"-out"_s, der}));
        qputenv("LINUXSHUN_PLUGIN_TEST_KEY", "test-key:" + read(der).right(64).toHex()); // 要在第一次用到公钥之前
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
        const auto base = u"http://127.0.0.1:%1"_s.arg(m_server.serverPort());
        qputenv("LINUXSHUN_PLUGIN_INDEX", (base + u"/index.json"_s).toUtf8());
        for (const auto& version : {u"1.0.0"_s, u"1.1.0"_s})
            QVERIFY(run(u"python3"_s, {u"-B"_s, QStringLiteral(OFFICIAL_FIXTURE), m_work.path(), m_key, u"--version"_s, version, u"--base-url"_s, base}));
    }

    // 没有网络时：包旁边的 index.json 和签名就是依据。
    void offlinePackageWithItsList()
    {
        QCOMPARE(install(pack(u"1.0.0"_s)), QString());
        const auto entry = scanned();
        QVERIFY2(entry.usable() && entry.official && entry.trusted() && entry.source == Entry::Source::User, qPrintable(entry.error));
        const auto program = installed() + u"/LinuxShunDemo"_s;
        QVERIFY(QFileInfo(program).isExecutable());
        QCOMPARE(bundled::executable(entry), program);
        const auto desktop = read(entryFile());
        QVERIFY2(desktop.contains("Exec=\"" + program.toUtf8() + "\" %f"), desktop.constData());
        QVERIFY(QFileInfo::exists(at(u"data/mime/packages/org.linuxshun.demo.xml"_s)));
    }

    void changedFilesLoseTheExemption()
    {
        const auto program = installed() + u"/LinuxShunDemo"_s;
        const auto original = read(program);
        const auto entry = scanned();
        QVERIFY(write(program, original + "x"));
        QVERIFY(bundled::executable(entry).isEmpty()); // 扫描之后改的，启动时也拦住
        QVERIFY(!scanned().usable() && !scanned().trusted());
        QVERIFY(!QFileInfo::exists(entryFile()));
        QVERIFY(write(program, original));
        QVERIFY(scanned().official);
        QVERIFY(write(installed() + u"/extra.so"_s, "x"));
        QVERIFY(!scanned().usable());
        QVERIFY(QFile::remove(installed() + u"/extra.so"_s));
        QVERIFY(QFile::link(u"/usr/bin/true"_s, installed() + u"/link"_s));
        QVERIFY(!scanned().usable());
        QVERIFY(QFile::remove(installed() + u"/link"_s));
        QVERIFY(scanned().official);
    }

    void theIdAloneGrantsNothing()
    {
        QVERIFY(write(m_user + u"/linuxshun.fake/plugin.json"_s,
            QJsonDocument(QJsonObject {{u"manifest"_s, 1}, {u"id"_s, u"linuxshun.fake"_s}, {u"name"_s, u"Fake"_s}, {u"version"_s, u"1.0.0"_s},
                {u"commands"_s, QJsonArray {QJsonObject {{u"id"_s, u"f"_s}, {u"title"_s, u"F"_s}, {u"keywords"_s, QJsonArray {u"f"_s}},
                    {u"run"_s, QJsonObject {{u"url"_s, u"https://example.org"_s}}}}}}}).toJson()));
        QVERIFY(!scanned(u"linuxshun.fake"_s).usable());
        // 同样的包，没有列表、列表被改过、换了钥匙签名，都装不上。
        const auto alone = at(u"alone/demo.wsplugin"_s);
        QVERIFY(QDir().mkpath(at(u"alone"_s)) && QFile::copy(pack(u"1.0.0"_s), alone));
        QVERIFY(write(at(u"alone/index.json"_s), read(at(u"1.0.0/index.json"_s)).replace("\"official\"", "\"official\" ")));
        QVERIFY(QFile::copy(at(u"1.0.0/index.json.sig"_s), at(u"alone/index.json.sig"_s)));
        QVERIFY(!install(alone).isEmpty());
        QVERIFY(QFile::remove(at(u"alone/index.json"_s)) && QFile::remove(at(u"alone/index.json.sig"_s)));
        QVERIFY(!install(alone).isEmpty());
        // 内置插件的编号装不进来，用户目录里的同名文件夹也盖不住它。
        QVERIFY(write(m_bundled + u"/linuxshun.fake/plugin.json"_s, read(m_user + u"/linuxshun.fake/plugin.json"_s)));
        const auto own = scanned(u"linuxshun.fake"_s);
        QVERIFY(own.usable() && own.source == Entry::Source::Bundled);
    }

    void downloadUpdateAndFailures()
    {
        const auto source = QString::fromUtf8(qgetenv("LINUXSHUN_PLUGIN_INDEX"));
        const auto web = ws::pluginFetcher(5000);
        const auto publish = [&](const QString& version) { m_server.root = at(version); };
        publish(u"1.1.0"_s);
        const auto list = updates::fetchSigned(source, web, signing::indexKeys());
        QVERIFY2(list.trusted && list.key == u"test-key", qPrintable(list.why));
        const auto index = gallery::parse(list.list.body, source, nullptr);
        QVERIFY(index && index->find(u"linuxshun.demo"));
        const auto item = *index->find(u"linuxshun.demo");
        QCOMPARE(gallery::stateOf(item, gallery::Local {true, u"1.0.0"_s, false}, u"9.0"_s), gallery::State::Update);

        m_server.cut = true;
        auto got = gallery::fetchPackage(item, web);
        QVERIFY(got.status != 200 || gallery::check(item, got.body) != gallery::Problem::None);
        m_server.cut = false;
        m_server.damage = true;
        got = gallery::fetchPackage(item, web);
        QVERIFY(got.status != 200 || gallery::check(item, got.body) == gallery::Problem::HashMismatch);
        m_server.damage = false;
        QCOMPARE(scanned().manifest->version, u"1.0.0"_s); // 失败的下载不动已装的版本

        got = gallery::fetchPackage(item, web);
        QCOMPARE(got.status, 200);
        QCOMPARE(gallery::check(item, got.body), gallery::Problem::None);
        QString error;
        const auto temporary = gallery::saveTemporary(item, got.body, &error); // 旁边没有列表，靠刚才核过签名的那份
        QCOMPARE(install(temporary), QString());
        QVERIFY(QFile::remove(temporary));
        QVERIFY(scanned().official);
        QCOMPARE(scanned().manifest->version, u"1.1.0"_s);

        // 签名对不上的列表不可信。
        QVERIFY(write(at(u"bad/index.json"_s), read(at(u"1.1.0/index.json"_s))));
        QVERIFY(write(at(u"bad/index.json.sig"_s), read(at(u"1.0.0/index.json.sig"_s))));
        publish(u"bad"_s);
        QVERIFY(!updates::fetchSigned(source, web, signing::indexKeys()).trusted);
        // 断网。
        m_server.close();
        const auto offline = updates::fetchSigned(source, web, signing::indexKeys());
        QVERIFY(!offline.trusted && offline.list.body.isEmpty());
        QVERIFY(gallery::fetchPackage(item, web).status != 200);
        QVERIFY(scanned().official);
    }

    // 列表到了而签名没到是网络问题：重试一次，仍不行就不交出列表，界面才会说网络而不是签名不对。
    void lostSignatureIsANetworkProblem()
    {
        const QByteArray list = R"({"schema":1,"generated":"2026-01-01T00:00:00Z","plugins":[]})";
        const auto source = u"https://example.invalid/index.json"_s;
        int asked = 0, lost = 0;
        long status = 0;
        const gallery::Fetcher web = [&](const QString& url, qint64, const gallery::Progress&) {
            gallery::Fetched got;
            if (!url.endsWith(u".sig")) { got.status = 200; got.body = list; return got; }
            ++asked;
            if (lost-- > 0) { got.error = 12002; return got; }
            got.status = status;
            if (status == 200) got.body = R"({"schema":1,"file":"index.json","signatures":[{"key":"nobody","algorithm":"ecdsa-p256-sha256","signature":"AAAA"}]})";
            return got;
        };
        lost = 9;
        auto result = updates::fetchSigned(source, web, signing::indexKeys());
        QVERIFY(!result.trusted && result.list.body.isEmpty());
        QCOMPARE(asked, 2);
        status = 404;
        lost = 0;
        result = updates::fetchSigned(source, web, signing::indexKeys());
        QVERIFY(!result.trusted && result.list.body == list); // 真的没有签名
        status = 200;
        lost = 1;
        result = updates::fetchSigned(source, web, signing::indexKeys());
        QVERIFY(!result.trusted && result.list.body == list); // 重试拿到了，但签名不对
    }
    void uninstall()
    {
        QVERIFY(QFileInfo::exists(entryFile()));
        QCOMPARE(install::remove(m_user, {}, u"linuxshun.demo"_s, true), QString());
        QVERIFY(!scanned().usable() && !QFileInfo::exists(entryFile()));
        QVERIFY(!QFileInfo::exists(at(u"data/mime/packages/org.linuxshun.demo.xml"_s)));
    }
};

} // namespace

QTEST_GUILESS_MAIN(OfficialTest)
#include "OfficialTest.moc"
