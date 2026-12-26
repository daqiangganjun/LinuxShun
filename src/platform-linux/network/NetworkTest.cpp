// 真实协议的测试：私有 Samba 和 WebDAV，只监听 127.0.0.1，由 network-test.sh 启动。
// 环境变量：NET_DAV、NET_DAV_AUTH、NET_DAV_TLS、NET_SMB（端口），NET_WORK（工作目录），NET_PASSWORD。
#include "Login.h"
#include "Mounted.h"
#include "RemoteCopy.h"
#include "RemoteFs.h"
#include "Dav.h"
#include "Smb.h"

#include "ContentIndex.h"
#include "ContentIndexer.h"
#include "IndexService.h"
#include "ShareIndexer.h"
#include "ShareLister.h"
#include "Unc.h"
#include "WebDav.h"

#include <QDir>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <pwd.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

using namespace ws;
using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using State = ShareIndexer::State;
using Problem = share::Problem;

namespace {
QString env(const char* name) { return qEnvironmentVariable(name); }
bool write(const QString& path, const QByteArray& bytes)
{
    if (!QDir().mkpath(QFileInfo(path).path())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
bool touch(const QString& path) { return write(path, {}); }
std::wstring wide(const QString& s) { return s.toStdWString(); }

struct Indexed {
    std::shared_ptr<FileIndex> index = std::make_shared<FileIndex>();
    std::unique_ptr<ShareIndexer> shares;
    explicit Indexed(const std::wstring& path, ShareIndexer::Options options = {})
    {
        options.shares = {{path, {}}};
        options.verifyEvery = options.verifyEveryUnwatched = 0min;
        options.retry = {.first = 150ms, .last = 300ms, .windows = 300ms, .answer = 3s, .problem = 300ms, .shown = 1ms};
        options.webDavPoll = 300ms;
        shares = std::make_unique<ShareIndexer>(ShareIndexer::Source {[this] { return index; }, [] { return true; }}, options, ShareIndexer::Callbacks {});
        shares->start();
    }
    ~Indexed() { shares->stop(); }
    ShareIndexer::Status status() const { return shares->statuses().front(); }
    bool reached(State state, int ms = 15000) const
    {
        for (QElapsedTimer t = started(); t.elapsed() < ms; QTest::qWait(20))
            if (status().state == state) return true;
        const auto s = status();
        qWarning("state %d problem %d error %lu items %zu", int(s.state), int(s.problem), s.error, s.items);
        return false;
    }
    bool has(const std::wstring& path) const
    {
        const auto lock = index->readLock();
        return index->findPath(path) != kNoEntry;
    }
    static QElapsedTimer started() { QElapsedTimer t; t.start(); return t; }
};
}

class NetworkTest : public QObject {
    Q_OBJECT
    QString work = env("NET_WORK"), smb = u"\\\\127.0.0.1:"_s + env("NET_SMB");
    std::wstring dav = webdav::uncFromUrl(wide(u"http://127.0.0.1:"_s + env("NET_DAV") + u"/"_s));
    std::wstring davAuth = webdav::uncFromUrl(wide(u"http://127.0.0.1:"_s + env("NET_DAV_AUTH") + u"/"_s));
    net::Login right {QString::fromUtf8(getpwuid(getuid())->pw_name), env("NET_PASSWORD")};

    std::wstring server(const std::wstring& path) const { return std::wstring(unc::host(path)); }
    static QStringList names(const std::vector<net::Item>& items)
    {
        QStringList list;
        for (const auto& i : items) list << QString::fromStdWString(i.name);
        list.sort();
        return list;
    }
    static std::pair<unsigned long, QByteArray> read(const std::wstring& path)
    {
        QByteArray bytes;
        const auto error = net::read(path, [](const net::Item&) { return true; }, [&](std::string_view part) {
            bytes.append(part.data(), qsizetype(part.size()));
            return true;
        });
        return {error, bytes};
    }

private slots:
    void initTestCase()
    {
        QVERIFY(!work.isEmpty() && !env("NET_SMB").isEmpty());
        net::install();
        QVERIFY(net::available(net::Kind::Smb));
        const QByteArray big(3'000'000, 'b');
        for (const auto& root : {work + u"/smb/docs/"_s, work + u"/dav/"_s}) {
            QVERIFY(write(root + u"季度 报告/合同 100%#1.txt"_s, "合同条款"_ba) && write(root + u"季度 报告/big.bin"_s, big)
                && touch(root + u"empty.txt"_s) && write(root + u"a+b & c.txt"_s, "plus"_ba));
            QVERIFY(QDir().mkpath(root + u"空文件夹"_s));
        }
        QVERIFY(write(work + u"/smb/readonly/只读.txt"_s, "r"_ba) && write(work + u"/smb/public/open.txt"_s, "p"_ba));
    }
    void init()
    {
        for (const auto& path : {wide(smb), dav, davAuth}) net::forgetLogin(server(path));
    }

    void addresses()
    {
        QCOMPARE(QString::fromStdWString(net::fromSmbUrl(L"smb://NAS/资料/a%20b")), u"\\\\nas\\资料\\a b"_s);
        QCOMPARE(QString::fromStdWString(net::fromSmbUrl(L"smb://me:secret@nas:1445/docs/")), u"\\\\nas:1445\\docs\\"_s);
        QCOMPARE(QString::fromStdWString(net::fromSmbUrl(L"smb://nas")), u"\\\\nas"_s);
        QVERIFY(net::fromSmbUrl(L"https://nas/docs").empty() && net::fromSmbUrl(L"smb://").empty());
        QVERIFY(net::hasPassword(L"smb://me:secret@nas/docs") && !net::hasPassword(L"smb://me@nas/docs"));
        // “复制路径”各入口都经它：共享给地址，本机路径原样。
        QCOMPARE(net::addressOf(u"\\\\nas\\docs\\a b.txt"_s), u"smb://nas/docs/a b.txt"_s);
        QCOMPARE(net::addressOf(u"/home/me/a b.txt"_s), u"/home/me/a b.txt"_s);
        QCOMPARE(net::urlOf(L"\\\\nas:1445\\docs\\a b#1.txt").toEncoded(QUrl::FullyEncoded), "smb://nas:1445/docs/a%20b%231.txt"_ba);
        QCOMPARE(net::urlOf(L"\\\\nas@SSL@5006\\dav\\资料").toEncoded(QUrl::FullyEncoded), "https://nas:5006/dav/%E8%B5%84%E6%96%99"_ba);
        QVERIFY(unc::isServer(wide(smb)) && !unc::canonicalRoot(wide(smb)).empty());
    }

    void listAndRead_data()
    {
        QTest::addColumn<QString>("root");
        QTest::newRow("smb") << smb + u"\\docs"_s;
        QTest::newRow("dav") << QString::fromStdWString(dav);
        QTest::newRow("dav-auth") << QString::fromStdWString(davAuth);
    }
    void listAndRead()
    {
        QFETCH(QString, root);
        const auto path = wide(root);
        if (path != dav) net::useLogin(server(path), right);
        std::vector<net::Item> items;
        QCOMPARE(net::list(path, items), 0ul);
        QCOMPARE(names(items), QStringList({u"a+b & c.txt"_s, u"empty.txt"_s, u"季度 报告"_s, u"空文件夹"_s}));
        for (const auto& i : items) {
            const bool folder = i.attributes & FILE_ATTRIBUTE_DIRECTORY;
            QCOMPARE(folder, i.name == L"季度 报告" || i.name == L"空文件夹");
            QVERIFY(folder || i.written > 0);
        }
        QCOMPARE(net::list(path + L"\\季度 报告", items), 0ul);
        QCOMPARE(names(items), QStringList({u"big.bin"_s, u"合同 100%#1.txt"_s}));
        QCOMPARE(net::list(path + L"\\空文件夹", items), 0ul);
        QVERIFY(items.empty());
        QCOMPARE(read(path + L"\\季度 报告\\合同 100%#1.txt"), std::pair(0ul, "合同条款"_ba));
        QCOMPARE(read(path + L"\\a+b & c.txt"), std::pair(0ul, "plus"_ba));
        QCOMPARE(read(path + L"\\empty.txt"), std::pair(0ul, QByteArray()));
        const auto big = read(path + L"\\季度 报告\\big.bin");
        QCOMPARE(big.second, QByteArray(3'000'000, 'b'));
        QCOMPARE(read(path + L"\\没有.txt").first, ERROR_FILE_NOT_FOUND);
        net::Item item;
        QCOMPARE(net::stat(path + L"\\季度 报告\\big.bin", item), 0ul);
        QCOMPARE(item.size, 3'000'000u);
        const auto expected = QFileInfo((path == wide(smb + u"\\docs"_s) ? work + u"/smb/docs"_s : work + u"/dav"_s) + u"/季度 报告/big.bin"_s).lastModified();
        QCOMPARE(fileTimeOf(item.written), FileTime(expected.toSecsSinceEpoch()));
    }

    void signIn()
    {
        const auto docs = wide(smb + u"\\docs"_s);
        // 没有登录、密码不对、用户不对都要归为“需要登录”，不能显示成在线 0 项。
        const auto problem = [](const std::wstring& path) { return share::classify(share::openRoot(path), true); };
        QCOMPARE(problem(docs), Problem::NeedsSignIn);
        QCOMPARE(problem(davAuth), Problem::NeedsSignIn);
        for (const auto& path : {docs, davAuth}) {
            net::useLogin(server(path), {right.user, u"wrong"_s});
            QCOMPARE(problem(path), Problem::NeedsSignIn);
            net::useLogin(server(path), {u"nobody-here"_s, u"wrong"_s});
            QCOMPARE(problem(path), Problem::NeedsSignIn);
            net::useLogin(server(path), right);
            QCOMPARE(problem(path), Problem::None);
            net::useLogin(server(path), {right.user, u"wrong"_s}); // 换掉之后不再沿用旧连接
            QCOMPARE(problem(path), Problem::NeedsSignIn);
        }
        net::forgetLogin(server(docs));
        QCOMPARE(problem(wide(smb + u"\\public"_s)), Problem::None); // 来宾
        QCOMPARE(problem(wide(smb + u"\\nosuch"_s)), Problem::NotFound);
        QCOMPARE(problem(dav + L"\\nosuch"), Problem::NotFound);
    }

    // 密码不对和没有权限，libsmbclient 都报 EACCES，再列一次共享才分得清。
    void refusedOrForbidden()
    {
        const auto docs = wide(smb + u"\\docs"_s), secret = wide(smb + u"\\readonly\\locked"_s);
        QVERIFY(QDir().mkpath(work + u"/smb/readonly/locked"_s) && !::chmod(QFile::encodeName(work + u"/smb/readonly/locked"_s), 0));
        const auto cleanup = qScopeGuard([&] { ::chmod(QFile::encodeName(work + u"/smb/readonly/locked"_s), 0700); });
        net::useLogin(server(docs), {right.user, u"wrong"_s});
        QCOMPARE(net::checkLogin(docs), ERROR_LOGON_FAILURE);
        QCOMPARE(net::checkLogin(davAuth), ERROR_NOT_AUTHENTICATED); // 还没有登录
        net::useLogin(server(davAuth), {right.user, u"wrong"_s});
        QCOMPARE(net::checkLogin(davAuth), ERROR_LOGON_FAILURE);
        net::useLogin(server(docs), right);
        QCOMPARE(net::checkLogin(docs), 0ul);
        std::vector<net::Item> items;
        QCOMPARE(net::list(secret, items), ERROR_ACCESS_DENIED);
        QCOMPARE(net::signInRefused(server(docs)), false);
    }

    // 证书不受信任、根目录返回没见过的错误，都不能显示成在线 0 项。
    void rootFailures()
    {
        const auto tls = webdav::uncFromUrl(wide(u"https://127.0.0.1:"_s + env("NET_DAV_TLS") + u"/"_s));
        std::vector<net::Item> items;
        {
            Indexed i(tls);
            QVERIFY(i.reached(State::Problem));
            QCOMPARE(i.status().problem, Problem::Signing);
        }
        const auto before = QSslConfiguration::defaultConfiguration();
        auto trusting = before;
        trusting.addCaCertificate(QSslCertificate::fromPath(work + u"/cert.pem"_s).first());
        QSslConfiguration::setDefaultConfiguration(trusting);
        net::forgetLogin(server(tls)); // 换新连接，不沿用刚才失败的
        const auto error = net::list(tls, items);
        QSslConfiguration::setDefaultConfiguration(before);
        QCOMPARE(error, 0ul);
        QVERIFY(names(items).contains(u"季度 报告"_s));

        for (const auto& [status, problem] : {std::pair("423", Problem::Dropped), {"507", Problem::Other}, {"403", Problem::Other}}) {
            QVERIFY(write(work + u"/dav-ctl/status"_s, status));
            const auto cleanup = qScopeGuard([&] { QFile::remove(work + u"/dav-ctl/status"_s); });
            Indexed i(dav);
            QVERIFY2(i.reached(State::Problem), status);
            QCOMPARE(i.status().problem, problem);
        }
    }

    void serverShares()
    {
        net::useLogin(server(wide(smb)), right);
        unsigned long error = 1;
        const auto shares = share::listShares(server(wide(smb)), &error);
        QCOMPARE(error, 0ul);
        QCOMPARE(shares, (std::vector<std::wstring> {L"docs", L"public", L"readonly"})); // 没有 hidden$ 和 IPC$
    }

    // 添加、远端增删改、服务器停止与恢复。监听、核对间隔和离线判断都是上游的。
    void indexSmb()
    {
        const auto root = work + u"/smb/docs/"_s;
        const auto docs = wide(smb + u"\\docs"_s);
        Indexed i(docs);
        QVERIFY(i.reached(State::Problem));
        QCOMPARE(i.status().problem, Problem::NeedsSignIn);
        net::useLogin(server(docs), right);
        i.shares->verifyNow(docs);
        QVERIFY(i.reached(State::Online));
        QCOMPARE(i.status().items, 6u);
        QVERIFY(i.has(docs + L"\\季度 报告\\合同 100%#1.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(i.status().watching, 10000);
        // 服务器通知。在服务器本机上的改动，Samba 只通知最上层的，更深的靠定时核对。
        QVERIFY(touch(root + u"实时.txt"_s));
        QTRY_VERIFY_WITH_TIMEOUT(i.has(docs + L"\\实时.txt"), 5000);
        QVERIFY(QFile::rename(root + u"实时.txt"_s, root + u"改名 后.txt"_s));
        QTRY_VERIFY_WITH_TIMEOUT(i.has(docs + L"\\改名 后.txt") && !i.has(docs + L"\\实时.txt"), 5000);
        QVERIFY(QFile::remove(root + u"改名 后.txt"_s));
        QTRY_VERIFY_WITH_TIMEOUT(!i.has(docs + L"\\改名 后.txt"), 5000);

        control(u"smb-stop"_s);
        QTRY_VERIFY_WITH_TIMEOUT(share::probe(server(docs), 300ms, true) == share::Answer::None, 5000);
        i.shares->checkReach(docs);
        QVERIFY(i.reached(State::Problem));
        QVERIFY(i.shares->offline(docs + L"\\empty.txt"));
        QCOMPARE(i.status().items, 6u); // 条目都在
        QVERIFY(touch(root + u"离线时新增.txt"_s));
        control(u"smb-start"_s);
        QVERIFY(i.reached(State::Online, 20000));
        QTRY_VERIFY_WITH_TIMEOUT(i.has(docs + L"\\离线时新增.txt"), 10000);
        QVERIFY(QFile::remove(root + u"离线时新增.txt"_s));
    }
    void indexReadOnlyAndServer()
    {
        net::useLogin(server(wide(smb)), right);
        Indexed i(wide(smb)); // 整台服务器，包含只读共享
        QVERIFY(i.reached(State::Online));
        QCOMPARE(i.status().shareCount, 3u);
        QVERIFY(i.has(wide(smb + u"\\readonly\\只读.txt"_s)) && i.has(wide(smb + u"\\public\\open.txt"_s)));
    }
    void indexDav()
    {
        const auto root = work + u"/dav/"_s;
        Indexed i(dav);
        QVERIFY(i.reached(State::Online));
        QCOMPARE(i.status().items, 6u);
        QVERIFY(touch(root + u"新增.txt"_s) && QFile::remove(root + u"empty.txt"_s) && write(root + u"a+b & c.txt"_s, "changed!"_ba));
        i.shares->verifyNow(dav);
        QTRY_VERIFY_WITH_TIMEOUT(i.has(dav + L"\\新增.txt") && !i.has(dav + L"\\empty.txt"), 5000);
        {
            const auto lock = i.index->readLock();
            QCOMPARE(unpackSize(i.index->size(i.index->findPath(dav + L"\\a+b & c.txt"))), std::uint64_t {8});
        }
        // 服务器不应答：界面用的查询有时限，标为离线，恢复后继续。
        QVERIFY(touch(work + u"/dav-ctl/hang"_s));
        auto t = Indexed::started();
        QVERIFY(!share::reachablePath(dav, true, 500ms));
        QVERIFY(t.elapsed() < 1500);
        QVERIFY(i.reached(State::Problem, 20000));
        QVERIFY(QFile::remove(work + u"/dav-ctl/hang"_s));
        QVERIFY(i.reached(State::Online, 20000));
        QVERIFY(touch(root + u"empty.txt"_s) && QFile::remove(root + u"新增.txt"_s) && write(root + u"a+b & c.txt"_s, "plus"_ba));
    }
    // 服务器卡住时停止，不等它。
    void stopWhileHung_data()
    {
        QTest::addColumn<bool>("smbServer");
        QTest::newRow("smb") << true;
        QTest::newRow("dav") << false;
    }
    void stopWhileHung()
    {
        QFETCH(bool, smbServer);
        const auto path = smbServer ? wide(smb + u"\\docs"_s) : dav;
        net::useLogin(server(path), right);
        std::vector<net::Item> items;
        QCOMPARE(net::list(path, items), 0ul);
        if (smbServer) control(u"smb-pause"_s);
        else QVERIFY(touch(work + u"/dav-ctl/hang"_s));
        const auto cleanup = qScopeGuard([&] {
            if (smbServer) control(u"smb-resume"_s);
            else QFile::remove(work + u"/dav-ctl/hang"_s);
        });
        std::atomic<bool> stop {false};
        std::thread later([&] { std::this_thread::sleep_for(300ms); stop = true; });
        const auto t = Indexed::started();
        const auto error = net::list(path + L"\\季度 报告", items, [&] { return stop.load(); });
        later.join();
        QCOMPARE(error, ERROR_CANCELLED);
        QVERIFY2(t.elapsed() < 1000, QByteArray::number(t.elapsed()).constData());
    }

    // 名字和内容都从服务器来，经过上游的 ShareContent 进内容索引。
    void contents()
    {
        for (const auto& path : {wide(smb + u"\\docs"_s), dav}) {
            net::useLogin(server(path), right);
            const auto file = path + L"\\季度 报告\\合同 100%#1.txt";
            const auto text = remotecontent::readFile(file, 0, false, nullptr, {});
            QCOMPARE(text.text.outcome, ContentIndexer::Outcome::Indexed);
            QCOMPARE(text.text.bytes, 12);
            QVERIFY(!text.text.text.isEmpty());
            const auto large = remotecontent::readFile(path + L"\\季度 报告\\big.bin", 1000, false, nullptr, {});
            QVERIFY(large.text.large && large.text.outcome == ContentIndexer::Outcome::Empty);
            QCOMPARE(remotecontent::readErrorOf(remotecontent::readFile(path + L"\\没有.txt", 0, false, nullptr, {}).text.error), remotecontent::ReadError::Gone);
        }
    }
    void copies()
    {
        QTemporaryDir folder(work + u"/copies-XXXXXX"_s);
        net::setCopyFolder(folder.path());
        net::useLogin(server(wide(smb)), right);
        const auto remote = smb + u"\\docs\\季度 报告\\合同 100%#1.txt"_s;
        const auto copy = net::fetch(remote, 0, {});
        QCOMPARE(copy.error, 0ul);
        QCOMPARE(QFileInfo(copy.path).fileName(), u"合同 100%#1.txt"_s);
        struct stat info {};
        QVERIFY(!::stat(QFile::encodeName(copy.path), &info) && (info.st_mode & 0777) == 0400);
        QFile file(copy.path);
        QVERIFY(file.open(QIODevice::ReadOnly) && file.readAll() == "合同条款"_ba);
        QCOMPARE(net::fetch(remote, 0, {}).path, copy.path); // 不重复下载
        QVERIFY(net::fetch(smb + u"\\docs\\季度 报告\\big.bin"_s, 1000, {}).tooLarge);
        QVERIFY(net::fetch(smb + u"\\docs\\季度 报告"_s, 0, {}).folder);
        QVERIFY(write(folder.filePath(u"别人的.txt"_s), "keep"_ba));
        net::setCopyFolder(folder.path());
        QVERIFY(!QFileInfo::exists(copy.path) && QFileInfo::exists(folder.filePath(u"别人的.txt"_s))); // 只清自己的
    }
    void withoutLibrary()
    {
        const auto missing = net::makeSmb({}, "libsmbclient-not-installed.so.0");
        QVERIFY(!missing->available());
        std::vector<net::Item> items;
        const auto error = missing->list(wide(smb + u"\\docs"_s), items, {});
        QVERIFY(share::affectsShare(share::classify(error, true))); // 不会显示成在线 0 项
        const auto installed = net::transport(net::Kind::Smb);
        net::setTransport(net::Kind::Smb, missing);
        const auto answer = share::probe(server(wide(smb)), 1s, true);
        net::setTransport(net::Kind::Smb, installed);
        QCOMPARE(answer, share::Answer::None); // 刚核对过的共享也不再显示为在线
        QVERIFY(share::probe(server(wide(smb)), 1s, true) != share::Answer::None);
    }

    // 一万个文件的首次读取与再次核对。
    void tenThousand_data()
    {
        QTest::addColumn<bool>("smbServer");
        QTest::newRow("smb") << true;
        QTest::newRow("dav") << false;
    }
    void tenThousand()
    {
        QFETCH(bool, smbServer);
        const auto root = work + (smbServer ? u"/smb/public/many"_s : u"/dav/many"_s);
        for (int d = 0; d < 99; ++d)
            for (int f = 0; f < 80; ++f) QVERIFY(touch(root + u"/目录 %1/文件 %2.txt"_s.arg(d).arg(f)));
        for (int f = 0; f < 2000; ++f) QVERIFY(touch(root + u"/超大目录/f%1.txt"_s.arg(f)));
        const auto path = smbServer ? wide(smb + u"\\public\\many"_s) : dav + L"\\many";
        qputenv("LINUXSHUN_USER", "present");
        const auto cleanup = qScopeGuard([&] { qunsetenv("LINUXSHUN_USER"); QDir(root).removeRecursively(); });
        auto t = Indexed::started();
        Indexed i(path);
        QVERIFY(i.reached(State::Online, 25000));
        QCOMPARE(i.status().items, 10020u);
        const auto first = t.restart();
        i.shares->verifyNow(path);
        QTRY_VERIFY_WITH_TIMEOUT(!i.status().checking && i.status().state == State::Online, 25000);
        qInfo("%s: 10020 items, first pass %lld ms, next pass %lld ms", smbServer ? "SMB" : "WebDAV", first, t.elapsed());
    }

private:
    // 由脚本停止、启动、暂停 Samba。
    void control(const QString& what)
    {
        QVERIFY(touch(work + u"/control/"_s + what));
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(work + u"/control/"_s + what), 10000);
    }
};
QTEST_GUILESS_MAIN(NetworkTest)
#include "NetworkTest.moc"
