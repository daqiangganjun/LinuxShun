// 第三方插件沙箱的反向测试：逐项去做不该做到的事，再看宿主侧的准入、授权与停用。
#include "Access.h"
#include "Backends.h"
#include "Catalog.h"
#include "Host.h"
#include "Install.h"
#include "Packages.h"
#include "PluginNetwork.h"
#include "Updates.h"
#include "Sandbox.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace ws::plugin;

namespace {
void put(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size());
}
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

class IsolationTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_root {QDir::tempPath() + u"/iso-XXXXXX"_s};
    QString m_home, m_plugins;
    int m_tcp = -1, m_abstract = -1, m_bus = -1;
    quint16 m_port = 0;
    QString m_abstractName, m_busPath;

    int listener(int family, const sockaddr* address, socklen_t size)
    {
        const int fd = ::socket(family, SOCK_STREAM | SOCK_CLOEXEC, 0);
        return ::bind(fd, address, size) || ::listen(fd, 8) ? -1 : fd;
    }

    sandbox::Policy policy(const QString& id = u"test.probe"_s)
    {
        sandbox::Policy p;
        p.id = id;
        p.pluginDir = m_plugins + u'/' + id;
        p.dataDir = p.pluginDir + u".data"_s;
        QDir().mkpath(p.dataDir);
        put(p.pluginDir + u"/main.py"_s, read(QStringLiteral(ISOLATION_PROBE)));
        return p;
    }

    QJsonObject probe(const sandbox::Policy& p, const QList<std::pair<QString, QString>>& extra = {}, QString* error = nullptr)
    {
        QStringList grants;
        for (const auto& g : p.grants) grants.append(g.path);
        const QJsonObject spec {{u"home"_s, m_home}, {u"host"_s, ::getpid()}, {u"tcp"_s, m_port}, {u"abstract"_s, m_abstractName},
            {u"bus"_s, m_busPath}, {u"port"_s, 47811}, {u"grants"_s, QJsonArray::fromStringList(grants)}};
        const auto cell = sandbox::Cell::make(p, {u"/usr/bin/python3"_s, {u"-u"_s, p.pluginDir + u"/main.py"_s}, {},
            extra + QList<std::pair<QString, QString>> {{u"WS_PLUGIN_DIR"_s, p.pluginDir}, {u"WS_DATA_DIR"_s, p.dataDir},
            {u"PROBE"_s, QString::fromUtf8(QJsonDocument(spec).toJson(QJsonDocument::Compact))}}}, error);
        if (!cell) return {};
        QProcess process;
        cell->attach(process);
        process.start();
        if (!process.waitForFinished(20000)) return {};
        const auto err = process.readAllStandardError();
        if (!err.isEmpty()) qWarning().noquote() << err;
        return QJsonDocument::fromJson(process.readAllStandardOutput()).object();
    }

    QString plugin(const QString& id, const QByteArray& script, const QByteArray& more = {}, const char* mode = "resident")
    {
        const auto dir = m_plugins + u'/' + id;
        put(dir + u"/plugin.json"_s, "{\"manifest\":1,\"id\":\"" + id.toUtf8() + "\",\"name\":\"Test\",\"version\":\"1.0.0\",\"runtime\":{\"mode\":\""
            + mode + "\",\"program\":\"python\",\"script\":\"main.py\",\"timeoutMs\":8000}," + more
            + "\"commands\":[{\"id\":\"main\",\"keyword\":\"probe\",\"title\":\"Probe\"}]}");
        put(dir + u"/main.py"_s, script);
        put(dir + u"/winshun.py"_s, read(QStringLiteral(PLUGIN_SDK)));
        return dir;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        m_home = QDir::homePath();
        m_plugins = m_root.path() + u"/plugins"_s;
        put(m_home + u"/secret.txt"_s, "top secret");
        sockaddr_in tcp {};
        tcp.sin_family = AF_INET;
        tcp.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        m_tcp = listener(AF_INET, reinterpret_cast<const sockaddr*>(&tcp), sizeof tcp);
        socklen_t size = sizeof tcp;
        QVERIFY(m_tcp >= 0 && !::getsockname(m_tcp, reinterpret_cast<sockaddr*>(&tcp), &size));
        m_port = ntohs(tcp.sin_port);
        sockaddr_un local {};
        local.sun_family = AF_UNIX;
        m_abstractName = u"isolation-%1"_s.arg(::getpid());
        const auto name = m_abstractName.toLatin1();
        std::copy(name.begin(), name.end(), local.sun_path + 1);
        m_abstract = listener(AF_UNIX, reinterpret_cast<const sockaddr*>(&local), socklen_t(offsetof(sockaddr_un, sun_path) + 1 + std::size_t(name.size())));
        local = {};
        local.sun_family = AF_UNIX;
        m_busPath = m_root.path() + u"/bus"_s;
        const auto path = m_busPath.toUtf8();
        QVERIFY(path.size() < qsizetype(sizeof local.sun_path));
        std::copy(path.begin(), path.end(), local.sun_path);
        m_bus = listener(AF_UNIX, reinterpret_cast<const sockaddr*>(&local), sizeof local);
        QVERIFY(m_abstract >= 0 && m_bus >= 0);
        qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=" + path);
        qputenv("HOST_SECRET_TOKEN", "leaked");
        qputenv("WAYLAND_DISPLAY", "wayland-0");
        qputenv("DISPLAY", ":0");
    }

    void deniesByDefault()
    {
        const auto seen = probe(policy());
        QVERIFY(!seen.isEmpty());
        QCOMPARE(seen[u"home"_s].toString(), u"ENOENT"_s);
        QCOMPARE(seen[u"secret"_s].toString(), u"ENOENT"_s);
        QCOMPARE(seen[u"plugin"_s].toString(), u"EROFS"_s);
        QCOMPARE(seen[u"system"_s].toString(), u"EROFS"_s);
        QCOMPARE(seen[u"root"_s].toString(), u"EROFS"_s);
        QCOMPARE(seen[u"data"_s].toString(), u"ok"_s);
        QCOMPARE(read(policy().dataDir + u"/kept"_s), QByteArray("x"));
        // 网络、总线与合成器。
        QCOMPARE(seen[u"interfaces"_s].toArray(), QJsonArray {u"lo"_s});
        QCOMPARE(seen[u"loopback"_s].toString(), u"ECONNREFUSED"_s);
        QCOMPARE(seen[u"abstract"_s].toString(), u"ECONNREFUSED"_s);
        QCOMPARE(seen[u"bus"_s].toString(), u"ENOENT"_s);
        QCOMPARE(seen[u"vsock"_s].toString(), u"EAFNOSUPPORT"_s);
        QCOMPARE(seen[u"run"_s].toArray(), QJsonArray {u"plugin"_s});
        // 其他进程、宿主的描述符和环境变量。
        QCOMPARE(seen[u"host"_s].toString(), u"ESRCH"_s);
        QVERIFY(seen[u"processes"_s].toInt() <= 3);
        QVERIFY2(seen[u"descriptors"_s].toObject().keys() == (QStringList {u"0"_s, u"1"_s, u"2"_s}),
            QJsonDocument(seen[u"descriptors"_s].toObject()).toJson(QJsonDocument::Compact));
        for (const auto name : {u"HOST_SECRET_TOKEN"_s, u"DBUS_SESSION_BUS_ADDRESS"_s, u"WAYLAND_DISPLAY"_s, u"DISPLAY"_s})
            QVERIFY2(!seen[u"environment"_s].toArray().contains(name), qPrintable(name));
        for (const auto name : {u"machine-id"_s, u"resolv.conf"_s, u"shadow"_s, u"hostname"_s})
            QVERIFY2(!seen[u"etc"_s].toArray().contains(name), qPrintable(name));
        for (const auto name : {u"ptrace"_s, u"keyctl"_s, u"unshare"_s, u"mount"_s, u"bpf"_s}) QCOMPARE(seen[name].toString(), u"EPERM"_s);
        QCOMPARE(seen[u"thread"_s].toString(), u"ok"_s);
        QCOMPARE(seen[u"child"_s].toString(), u"ok"_s);
    }

    void opensOnlyWhatWasAllowed()
    {
        auto p = policy();
        p.network = true;
        auto seen = probe(p);
        QCOMPARE(seen[u"loopback"_s].toString(), u"ok"_s);
        QCOMPARE(seen[u"abstract"_s].toString(), u"EPERM"_s); // X11 和旧式总线常用抽象套接字
        QCOMPARE(seen[u"bus"_s].toString(), u"ENOENT"_s);
        QCOMPARE(seen[u"listen"_s].toString(), u"EACCES"_s);
        QCOMPARE(seen[u"secret"_s].toString(), u"ENOENT"_s);
        p.network = false;
        p.listen = true;
        p.tcpPorts = {{47811, 47811}};
        seen = probe(p);
        QCOMPARE(seen[u"listen"_s].toString(), u"ok"_s);
        QCOMPARE(seen[u"listen2"_s].toString(), u"EACCES"_s);
        QCOMPARE(seen[u"loopback"_s].toString(), u"EACCES"_s);
        p = policy();
        p.processes = false;
        seen = probe(p);
        QCOMPARE(seen[u"child"_s].toString(), u"EPERM"_s);
        QCOMPARE(seen[u"thread"_s].toString(), u"ok"_s);
    }

    void foldersAreExact()
    {
        const auto notes = m_home + u"/notes"_s, photos = m_home + u"/photos"_s, link = m_home + u"/link"_s;
        put(notes + u"/note.txt"_s, "note");
        put(photos + u"/note.txt"_s, "photo");
        auto p = policy();
        p.grants = {{notes, true}, {photos, false}};
        const auto seen = probe(p)[u"grants"_s].toObject();
        QCOMPARE(seen[notes].toArray(), (QJsonArray {u"note"_s, u"ok"_s}));
        QCOMPARE(seen[photos].toArray(), (QJsonArray {u"photo"_s, u"EROFS"_s}));
        // 插件把授权的位置换成链接，也带不进别的文件夹。
        QFile::remove(link);
        QVERIFY(QFile::link(m_home, link));
        p.grants = {{link, false}};
        QString error;
        QVERIFY(probe(p, {}, &error).isEmpty());
        QVERIFY2(error.contains(u"符号链接"_s), qPrintable(error));
    }

    void settingsCannotGrantThemselves()
    {
        const auto vault = m_home + u"/vault"_s;
        QDir().mkpath(vault);
        QDir().mkpath(m_home + u"/.ssh"_s);
        QString error;
        const auto manifest = Manifest::parse("{\"manifest\":1,\"id\":\"test.vault\",\"name\":\"V\",\"version\":\"1\",\"permissions\":[\"files:write\"],"
            "\"runtime\":{\"mode\":\"once\",\"program\":\"python\"},\"commands\":[{\"id\":\"a\",\"keyword\":\"a\",\"title\":\"A\"}],"
            "\"settings\":[{\"key\":\"vault\",\"type\":\"folder\",\"title\":\"Vault\"}]}", &error);
        QVERIFY2(manifest, qPrintable(error));
        const auto given = [&](const QString& path) { return sandbox::accessFor(*manifest, {{u"vault"_s, path}}, m_plugins); };
        QVERIFY(given(vault).grants.isEmpty()); // 设置里有值，但不是用户在界面上选的
        const auto choose = [&](const QString& path) {
            sandbox::rememberChoice(m_plugins, u"test.vault"_s, u"vault"_s, path);
            return given(path);
        };
        QCOMPARE(choose(vault).grants, (QList<sandbox::Grant> {{vault, true}}));
        QVERIFY(given(m_home + u"/notes"_s).grants.isEmpty());
        for (const auto& path : {m_home, u"/"_s, u"/etc"_s, m_home + u"/.ssh"_s, m_plugins, m_root.path(), QFileInfo(m_home).path()})
            QVERIFY2(choose(path).grants.isEmpty(), qPrintable(path));
        QVERIFY(!sandbox::needsExtraFolder(*manifest));
    }

    void refusesWithoutBubblewrap()
    {
        sandbox::setBubblewrap(u"/usr/bin/bwrap-missing"_s);
        QString error;
        const auto cell = sandbox::Cell::make(policy(), {u"/usr/bin/python3"_s, {}, {}, {}}, &error);
        sandbox::setBubblewrap(u"/usr/bin/bwrap"_s);
        QVERIFY(!cell);
        QVERIFY(error.contains(u"bubblewrap"_s));
    }

    void argumentsStayInside()
    {
        QString error;
        QVERIFY(probe(policy(), {{u"A"_s, u"x\0--bind\0/\0/"_s}}, &error).isEmpty());
        QVERIFY(error.contains(u"空字符"_s));
        // 清单里的变量和设置里的密钥不进外层进程，也不在命令行上。
        const auto cell = sandbox::Cell::make(policy(), {u"/usr/bin/sleep"_s, {u"30"_s}, {},
            {{u"LD_PRELOAD"_s, u"/nonexistent.so"_s}, {u"WS_SETTINGS"_s, u"password-123"_s}}}, &error);
        QVERIFY2(cell, qPrintable(error));
        QProcess process;
        cell->attach(process);
        process.start();
        QVERIFY(process.waitForStarted());
        QTRY_VERIFY(!read(u"/proc/%1/cmdline"_s.arg(process.processId())).isEmpty());
        const auto base = u"/proc/%1/"_s.arg(process.processId());
        QVERIFY(!read(base + u"cmdline"_s).contains("password-123"));
        QVERIFY(!read(base + u"environ"_s).contains("LD_PRELOAD"));
        QVERIFY(!read(base + u"environ"_s).contains("HOST_SECRET_TOKEN"));
        process.kill();
        process.waitForFinished();
    }

    void leavesNothingBehind()
    {
        auto p = policy();
        const auto cell = sandbox::Cell::make(p, {u"/usr/bin/python3"_s, {u"-u"_s, p.pluginDir + u"/main.py"_s, u"linger"_s}, {},
            {{u"WS_PLUGIN_DIR"_s, p.pluginDir}}}, nullptr);
        QVERIFY(cell);
        QProcess process;
        cell->attach(process);
        process.start();
        QVERIFY(process.waitForReadyRead(10000));
        QStringList family;
        const std::function<void(const QString&)> walk = [&](const QString& pid) {
            family.append(pid);
            for (const auto& child : read(u"/proc/%1/task/%1/children"_s.arg(pid)).split(' '))
                if (child.toInt() > 0) walk(QString::fromLatin1(child));
        };
        walk(QString::number(process.processId()));
        QVERIFY(family.size() >= 6);
        process.kill();
        QVERIFY(process.waitForFinished());
        QTRY_VERIFY(std::ranges::none_of(family, [](const QString& pid) { return QFileInfo::exists(u"/proc/"_s + pid); }));
    }

    // bwrap 的子进程到启动末尾才会随父进程退出。在它启动的各个时刻停用，都不能留下卡住或继续运行的进程。
    void stopsWhileStarting()
    {
        const auto p = policy(u"test.race"_s);
        const auto left = [&] {
            QStringList found;
            for (const auto& pid : QDir(u"/proc"_s).entryList({u"[0-9]*"_s}, QDir::Dirs))
                if (read(u"/proc/%1/cmdline"_s.arg(pid)).contains(p.pluginDir.toUtf8())) found.append(pid);
            return found;
        };
        for (int round = 0; round < 150; ++round) {
            const auto cell = sandbox::Cell::make(p, {u"/usr/bin/python3"_s, {u"-u"_s, p.pluginDir + u"/main.py"_s, u"linger"_s}, {},
                {{u"WS_PLUGIN_DIR"_s, p.pluginDir}}}, nullptr);
            QVERIFY(cell);
            QProcess process;
            cell->attach(process);
            process.start();
            QVERIFY(process.waitForStarted());
            ::usleep(useconds_t(round * 100));
            sandbox::Cell::kill(process);
            QVERIFY(process.waitForFinished());
        }
        QTest::qWait(200);
        const auto found = left();
        for (const auto& pid : found) ::kill(pid.toInt(), SIGKILL);
        QVERIFY2(found.isEmpty(), qPrintable(found.join(u' ')));
    }

    void limitsMemory()
    {
        auto p = policy();
        p.memoryMB = 96;
        const auto cell = sandbox::Cell::make(p, {u"/usr/bin/python3"_s, {p.pluginDir + u"/main.py"_s, u"grow"_s}, {}, {}}, nullptr);
        QVERIFY(cell);
        QProcess process;
        cell->attach(process);
        process.start();
        QVERIFY(process.waitForFinished(20000));
        QVERIFY(process.exitCode() != 0);
    }

    // 有 systemd 用户管理器时外面多一层 systemd-run。这里的管理器是假的，只核对请求和隔离，不验证内核限制。
    void asksSystemdForLimits()
    {
        if (!QFileInfo::exists(u"/usr/bin/systemd-run"_s)) QSKIP("systemd-run is not installed");
        const auto runtime = qgetenv("XDG_RUNTIME_DIR");
        const auto restore = qScopeGuard([&] { qputenv("XDG_RUNTIME_DIR", runtime); });
        const auto folder = m_root.path() + u"/r"_s;
        QVERIFY(QDir().mkpath(folder + u"/systemd"_s));
        QProcess manager;
        manager.start(u"/usr/bin/python3"_s, {QStringLiteral(SYSTEMD_MANAGER), folder + u"/systemd/private"_s});
        if (!manager.waitForReadyRead(5000) || manager.readLine() != "ready\n") QSKIP("python3-gi is not installed");
        qputenv("XDG_RUNTIME_DIR", folder.toUtf8());
        const auto request = [&] {
            if (!manager.bytesAvailable()) manager.waitForReadyRead(5000);
            return manager.readLine().trimmed().split('|');
        };
        auto p = policy();
        p.memoryMB = 96;
        p.cpuPercent = 50;
        p.tasks = 40;
        for (const bool network : {false, true}) {
            p.network = network;
            const auto seen = probe(p);
            const auto asked = request();
            QVERIFY2(asked.value(0).startsWith("linuxshun-plugin-test.probe-") && asked.value(0).endsWith(".scope"), asked.join('|'));
            for (const char* limit : {"MemoryMax=100663296", "MemorySwapMax=0", "CPUQuotaPerSecUSec=500000", "TasksMax=40"})
                QVERIFY2(asked.contains(limit), limit);
            QCOMPARE(seen[u"secret"_s].toString(), u"ENOENT"_s);
            QCOMPARE(seen[u"plugin"_s].toString(), u"EROFS"_s);
            QCOMPARE(seen[u"data"_s].toString(), u"ok"_s);
            QCOMPARE(seen[u"bus"_s].toString(), u"ENOENT"_s);
            QCOMPARE(seen[u"abstract"_s].toString(), network ? u"EPERM"_s : u"ECONNREFUSED"_s);
            QCOMPARE(seen[u"loopback"_s].toString(), network ? u"ok"_s : u"ECONNREFUSED"_s);
            QCOMPARE(seen[u"host"_s].toString(), u"ESRCH"_s);
            QCOMPARE(seen[u"descriptors"_s].toObject().keys(), (QStringList {u"0"_s, u"1"_s, u"2"_s}));
            for (const auto name : {u"DBUS_SESSION_BUS_ADDRESS"_s, u"INVOCATION_ID"_s, u"SYSTEMD_EXEC_PID"_s})
                QVERIFY2(!seen[u"environment"_s].toArray().contains(name), qPrintable(name));
        }
        // 管理器连不上时插件不会启动，也不会改成没有限制地运行。
        manager.kill();
        manager.waitForFinished();
        QVERIFY(QFileInfo::exists(folder + u"/systemd/private"_s));
        QVERIFY(probe(policy()).isEmpty());
        QVERIFY(sandbox::explain({u"Failed to connect to user scope bus via local transport: Connection refused"_s}).contains(u"systemd"_s));
    }

    void refusesForeignPackages()
    {
        QString error;
        const auto parse = [&](const char* id, const char* program) {
            return *Manifest::parse(QByteArray("{\"manifest\":1,\"id\":\"") + id + "\",\"name\":\"N\",\"version\":\"1\",\"runtime\":{\"mode\":\"resident\",\"program\":\""
                + program + "\"},\"commands\":[{\"id\":\"a\",\"keyword\":\"a\",\"title\":\"A\"}]}", &error);
        };
        QVERIFY(sandbox::refusal(parse("winshun.capture", "python")).contains(u"官方"_s));
        QVERIFY(sandbox::refusal(parse("a.b", "tool.exe")).contains(u"Windows"_s));
        QVERIFY(sandbox::refusal(parse("a.b", "powershell")).contains(u"Windows"_s));
        for (const char* program : {"python", "node", "bin/tool"}) QVERIFY(sandbox::refusal(parse("a.b", program)).isEmpty());
        // 用户目录里冒充官方标识的文件夹盖不住随包的那份。
        const auto user = m_root.path() + u"/user"_s, bundled = m_root.path() + u"/bundled"_s;
        const QByteArray zero = "{\"manifest\":1,\"id\":\"winshun.go\",\"name\":\"%\",\"version\":\"9\",\"commands\":[{\"id\":\"a\",\"keyword\":\"a\",\"title\":\"A\",\"run\":{\"url\":\"https://example.com\"}}]}";
        put(user + u"/winshun.go/plugin.json"_s, QByteArray(zero).replace('%', "fake"));
        put(bundled + u"/winshun.go/plugin.json"_s, QByteArray(zero).replace('%', "real"));
        Catalog catalog(user, bundled);
        catalog.scan();
        QCOMPARE(catalog.entries().size(), std::size_t(1));
        QVERIFY(catalog.find(u"winshun.go")->source == Entry::Source::Bundled);
        QVERIFY(!install::inspect(user + u"/winshun.go"_s)->manifest);
    }

    void hostOpensNothingDangerous()
    {
        const auto dir = plugin(u"test.open"_s, "", "\"permissions\":[\"processes\"],");
        Entry entry;
        entry.id = u"test.open"_s;
        entry.dir = dir;
        entry.source = Entry::Source::User;
        entry.manifest = Manifest::load(dir + u"/plugin.json"_s, nullptr);
        const auto data = dir + u".data"_s;
        const auto blocked = [&](const QString& target, const QString& args = {}) { return !sandbox::openProblem(entry, data, target, args, {}).isEmpty(); };
        put(data + u"/run.sh"_s, "#!/bin/sh\n");
        put(data + u"/run.desktop"_s, "[Desktop Entry]\nType=Application\nExec=/bin/true\n");
        put(data + u"/page.txt"_s, "text");
        QVERIFY(blocked(data + u"/run.sh"_s) && blocked(data + u"/run.desktop"_s) && blocked(u"/usr/bin/env"_s, u"sh"_s) && blocked(u"sh"_s));
        QVERIFY(!blocked(data + u"/page.txt"_s) && !blocked(u"/usr/bin/true"_s) && !blocked(m_home));
        entry.manifest->permissions = {};
        QVERIFY(blocked(u"/usr/bin/true"_s));
    }

    void requirementsArePlain()
    {
        const auto dir = plugin(u"test.needs"_s, "");
        const auto parsed = [&](const QByteArray& text) {
            put(dir + u"/requirements.txt"_s, text);
            return sandbox::packages::wanted(dir, nullptr);
        };
        QCOMPARE(parsed("# note\nrequests==2.32.3\nPillow>=10,<12  # picture\nqrcode[pil]\n"), (QStringList {u"requests==2.32.3"_s, u"Pillow>=10,<12"_s, u"qrcode[pil]"_s}));
        for (const auto* line : {"--index-url https://evil.example/", "-e .", "git+https://example.com/x", "x @ https://example.com/x.whl", "./local", "a==1 --no-binary :all:"})
            QVERIFY2(!parsed(line), line);
    }

    // 经真实的宿主：查询、停用、Windows 专用模块、连续崩溃。
    void hostRunsAndStops()
    {
        plugin(u"test.echo"_s, "import winshun\nwinshun.serve(lambda q, p: [winshun.item('a', 'echo ' + q.text)], name='test.echo')\n");
        plugin(u"test.windows"_s, "import winreg\n");
        plugin(u"test.crash"_s, "import sys\nsys.exit(3)\n");
        Host::Options options;
        options.userPluginDir = m_plugins;
        options.elevatedHost = false;
        Host host(options);
        host.setBackoffScale(0.01);
        QSignalSpy results(&host, &Host::results), failed(&host, &Host::queryFailed), started(&host, &Host::processStarted);
        const auto ask = [&](const QString& id, int query) {
            for (const auto& e : host.catalog().entries()) host.setEnabled(e.id, e.id == id);
            host.query(u"probe hello"_s, ws::Scope::All, quint64(query));
        };
        ask(u"test.echo"_s, 1);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 15000);
        QCOMPARE(results.first().at(3).value<Items>().first().title, u"echo hello"_s);
        const auto pid = host.state(u"test.echo"_s).pid;
        QVERIFY(pid && !host.hasWindow(u"test.echo"_s));
        QVERIFY(sandbox::treeMemory(pid) > 4 << 20);
        host.setEnabled(u"test.echo"_s, false);
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(u"/proc/%1"_s.arg(pid)), 5000);
        ask(u"test.windows"_s, 2);
        QTRY_VERIFY_WITH_TIMEOUT(host.state(u"test.windows"_s).status == Host::State::Status::Crashed, 15000);
        QVERIFY2(host.state(u"test.windows"_s).error.contains(u"winreg"_s), qPrintable(host.state(u"test.windows"_s).error));
        started.clear();
        ask(u"test.crash"_s, 3);
        QTRY_VERIFY_WITH_TIMEOUT(host.state(u"test.crash"_s).status == Host::State::Status::Crashed, 20000);
        QCOMPARE(started.size(), 3);
    }

    // 需要联网，平时跳过：真实的插件库、签名、包，和从 PyPI 装依赖。
    void published()
    {
        if (!qEnvironmentVariableIsSet("LINUXSHUN_LIVE_NETWORK")) QSKIP("Set LINUXSHUN_LIVE_NETWORK=1 to reach GitHub and PyPI");
        const auto web = ws::pluginFetcher(30000);
        const auto list = updates::fetchSigned(QString(gallery::kIndexUrl), web, signing::indexKeys());
        QVERIFY2(list.trusted, qPrintable(list.why));
        const auto index = gallery::parse(list.list.body, QString(gallery::kIndexUrl), nullptr);
        QVERIFY(index && index->items.size() > 50);
        const auto* item = index->find(u"cola-ace.exchangerate");
        QVERIFY(item);
        const auto got = gallery::fetchPackage(*item, web);
        QCOMPARE(got.status, 200);
        QVERIFY(gallery::check(*item, got.body) == gallery::Problem::None);
        QCOMPARE(web(u"https://example.com/"_s, 1000, {}).status, 0); // 只连 GitHub

        const auto dir = plugin(u"test.six"_s, "import six, winshun\nwinshun.serve(lambda q, p: [winshun.item('a', 'six ' + six.__version__)], name='test.six')\n");
        put(dir + u"/requirements.txt"_s, "six==1.17.0\n");
        Host::Options options;
        options.userPluginDir = m_plugins;
        options.elevatedHost = false;
        Host host(options);
        for (const auto& e : host.catalog().entries()) host.setEnabled(e.id, e.id == u"test.six");
        QSignalSpy results(&host, &Host::results), failed(&host, &Host::queryFailed);
        host.query(u"probe x"_s, ws::Scope::All, 1);
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.first().at(2).toString().contains(u"Python"_s));
        std::optional<QString> outcome;
        sandbox::packages::install(m_plugins, u"test.six"_s, dir, {u"six==1.17.0"_s}, &host, [&](const QString& why) { outcome = why; });
        QTRY_VERIFY_WITH_TIMEOUT(outcome, 120000);
        QCOMPARE(*outcome, QString());
        host.query(u"probe y"_s, ws::Scope::All, 2);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 10000);
        QCOMPARE(results.first().at(3).value<Items>().first().title, u"six 1.17.0"_s);
        sandbox::packages::install(m_plugins, u"test.six"_s, dir, {u"no-such-package-linuxshun==9"_s}, &host, [&](const QString& why) { outcome = why; });
        outcome.reset();
        QTRY_VERIFY_WITH_TIMEOUT(outcome, 120000);
        QVERIFY(!outcome->isEmpty() && !QFileInfo::exists(m_plugins + u"/.packages/test.six"_s));
    }
};

QTEST_GUILESS_MAIN(IsolationTest)
#include "IsolationTest.moc"
