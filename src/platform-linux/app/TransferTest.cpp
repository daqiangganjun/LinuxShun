// 文件复制和移动的对照测试。由 transfer-test.sh 在私有挂载命名空间里运行，里面有小容量磁盘、只读磁盘和嵌套挂载。
#include <gio/gio.h> // 先于 Qt，避开 signals 宏
#include "FileTransfer.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTest>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace ws::filetransfer;

namespace {
void snapshot(const QByteArray& path, const QByteArray& name, QByteArrayList& rows)
{
    struct stat st;
    if (::lstat(path, &st)) return;
    auto row = name + ' ' + QByteArray::number(st.st_mode, 8);
    if (S_ISLNK(st.st_mode)) {
        QByteArray target(4096, 0);
        target.resize(::readlink(path, target.data(), 4096));
        row += " -> " + target;
    } else if (S_ISREG(st.st_mode)) {
        QFile file(QFile::decodeName(path));
        const int fd = ::open(path, O_RDONLY);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (fd >= 0 && file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) hash.addData(&file);
        row += ' ' + QByteArray::number(st.st_size) + ' ' + hash.result().toHex().first(12) + ' ' + QByteArray::number(qint64(st.st_mtim.tv_sec));
    } else row += ' ' + QByteArray::number(qint64(st.st_mtim.tv_sec));
    rows << row;
    if (!S_ISDIR(st.st_mode)) return;
    auto* dir = ::opendir(path);
    if (!dir) return;
    while (auto* item = ::readdir(dir))
        if (qstrcmp(item->d_name, ".") && qstrcmp(item->d_name, "..")) snapshot(path + '/' + item->d_name, name + '/' + item->d_name, rows);
    ::closedir(dir);
}
QByteArrayList snapshot(const QByteArray& path)
{
    QByteArrayList rows;
    snapshot(path, {}, rows);
    std::ranges::sort(rows);
    return rows;
}
bool put(const QByteArray& path, const QByteArray& text, int mode = 0644)
{
    const int fd = ::open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    const bool ok = fd >= 0 && ::write(fd, text, size_t(text.size())) == text.size() && !::fchmod(fd, mode_t(mode));
    ::close(fd);
    return ok;
}
bool exists(const QByteArray& path)
{
    struct stat st;
    return !::lstat(path, &st);
}
void age(const QByteArray& path)
{
    const timespec times[2] {{1700000000, 0}, {1700000000, 0}};
    ::utimensat(AT_FDCWD, path, times, AT_SYMLINK_NOFOLLOW);
}
}

class TransferTest : public QObject {
    Q_OBJECT
    QByteArray base, disk; // disk 是另一块小磁盘
    QByteArray from, here, other;
    int serial = 0;

    static Result go(QByteArrayList sources, const QByteArray& folder, bool move, GCancellable* cancel = nullptr)
    {
        return run({.sources = std::move(sources), .folder = folder, .move = move, .cancel = cancel, .progress = {}});
    }
    // 各种内容都有的一棵树，withLocked 时含只读目录。
    bool grow(const QByteArray& root, bool withLocked)
    {
        bool ok = !::mkdir(root, 0750) && !::mkdir(root + "/sub", 0755) && !::mkdir(root + "/sub/empty", 0700)
            && put(root + "/a.txt", "first") && put(root + "/.hidden", {}, 0600) && put(root + "/sub/tool", "#!/bin/sh\n", 0755)
            && put(root + "/sub/big", QByteArray(900000, 'x')) && put(root + "/sub/bad-\xff\xfename", "raw bytes")
            && !::symlink("a.txt", root + "/link") && !::symlink("/nowhere/at all", root + "/dangling") && !::symlink("sub", root + "/sub-link");
        if (withLocked) ok = ok && !::mkdir(root + "/locked", 0755) && put(root + "/locked/inside", "kept", 0444);
        for (const auto* name : {"/a.txt", "/sub/tool", "/sub/big", "/locked/inside", "/locked", "/sub/empty", "/sub", ""})
            if (exists(root + name)) age(root + name);
        if (withLocked) ok = ok && !::chmod(root + "/locked", 0555);
        return ok;
    }
    void clean(const QByteArray& folder) // 失败后目标里不能留下东西
    {
        QCOMPARE(snapshot(folder).size(), 1);
    }

private slots:
    void initTestCase()
    {
        base = qgetenv("TRANSFER_ROOT");
        QVERIFY(!base.isEmpty() && exists(base + "/disk"));
        disk = base + "/disk";
        struct stat a, b;
        QVERIFY(!::stat(base, &a) && !::stat(disk, &b) && a.st_dev != b.st_dev && getuid() != 0);
    }
    void init()
    {
        const auto n = QByteArray::number(++serial);
        from = base + "/from" + n;
        here = base + "/here" + n;
        other = disk + "/other" + n;
        QVERIFY(!::mkdir(from, 0755) && !::mkdir(here, 0755) && !::mkdir(other, 0755));
    }
    void cleanup()
    {
        // 小磁盘要让给下一项。
        QProcess::execute(u"/usr/bin/chmod"_s, {u"-R"_s, u"u+rwX"_s, QFile::decodeName(other)});
        QDir(QFile::decodeName(other)).removeRecursively();
    }

    void whole_data()
    {
        QTest::addColumn<bool>("move");
        QTest::addColumn<bool>("across");
        QTest::newRow("copy") << false << false;
        QTest::newRow("copy across") << false << true;
        QTest::newRow("move") << true << false;
        QTest::newRow("move across") << true << true;
    }
    void whole()
    {
        QFETCH(bool, move);
        QFETCH(bool, across);
        const auto folder = across ? other : here;
        const auto tree = from + "/tree dir";
        QVERIFY(grow(tree, !(move && across)));
        QVERIFY(put(from + "/单个 文件", "one") && !::symlink("tree dir", from + "/to-tree"));
        const auto before = snapshot(tree);
        const auto result = go({tree, from + "/单个 文件", from + "/to-tree"}, folder, move);
        QCOMPARE(result.code, Code::Done);
        QCOMPARE(result.finished, 3);
        QVERIFY(result.text().isEmpty());
        QCOMPARE(snapshot(folder + "/tree dir"), before);
        QCOMPARE(snapshot(folder + "/to-tree").value(0).contains("-> tree dir"), true); // 链接本身，不是它指向的目录
        QVERIFY(exists(folder + "/单个 文件"));
        QCOMPARE(snapshot(folder).size(), before.size() + 3); // 没有暂存目录残留
        if (move) QCOMPARE(snapshot(from).size(), 1);
        else QCOMPARE(snapshot(tree), before);
    }
    void conflict_data() { whole_data(); }
    void conflict()
    {
        QFETCH(bool, move);
        QFETCH(bool, across);
        const auto folder = across ? other : here;
        QVERIFY(put(from + "/first", "new") && put(from + "/taken", "new") && !::mkdir(from + "/dir", 0755) && put(from + "/dir/x", "new"));
        QVERIFY(put(folder + "/taken", "old") && !::mkdir(folder + "/dir", 0755) && put(folder + "/dir/y", "old"));
        const auto source = snapshot(from), target = snapshot(folder);
        for (const auto* name : {"/taken", "/dir"}) {
            const auto result = go({from + "/first", from + name}, folder, move);
            QCOMPARE(result.code, Code::Exists);
            QVERIFY(result.text().contains(QString::fromUtf8(name + 1)));
            QCOMPARE(snapshot(folder), target); // 动手之前就拒绝，前面的也没有处理
            QCOMPARE(snapshot(from), source);
        }
        // 悬空链接也算已有；两个来源重名同样拒绝。
        QVERIFY(!::symlink("/nowhere", folder + "/first"));
        QCOMPARE(go({from + "/first"}, folder, move).code, Code::Exists);
        QCOMPARE(go({from + "/taken", folder + "/taken"}, from + "/dir", move).code, Code::Exists);
        QCOMPARE(go({from + "/first"}, from, move).code, Code::Exists); // 粘回原处
        QCOMPARE(snapshot(from), source);
    }
    void readOnlyTarget_data()
    {
        QTest::addColumn<bool>("move");
        QTest::newRow("copy") << false;
        QTest::newRow("move") << true;
    }
    void readOnlyTarget()
    {
        QFETCH(bool, move);
        QVERIFY(put(from + "/f", "data") && !::chmod(here, 0555));
        const auto before = snapshot(from);
        QCOMPARE(go({from + "/f"}, here, move).code, Code::Denied);
        const auto result = go({from + "/f"}, base + "/readonly", move);
        QCOMPARE(result.code, Code::ReadOnly);
        QVERIFY(!result.text().isEmpty());
        QCOMPARE(snapshot(from), before);
        clean(here);
        clean(base + "/readonly");
    }
    void noSpace_data() { readOnlyTarget_data(); }
    void noSpace()
    {
        QFETCH(bool, move);
        QVERIFY(put(from + "/large", {}) && !::truncate(from + "/large", 64 << 20));
        const auto large = snapshot(from);
        QCOMPARE(go({from + "/large"}, other, move).code, Code::NoSpace);
        QCOMPARE(snapshot(from), large);
        clean(other);
        // 每个小文件实际占一页，预先估算够用，写到一半才满。
        const auto many = from + "/many";
        QVERIFY(!::mkdir(many, 0755));
        for (int i = 0; i < 6000; ++i) QVERIFY(put(many + '/' + QByteArray::number(i), "x"));
        const auto before = snapshot(many);
        QCOMPARE(go({many}, other, move).code, Code::NoSpace);
        QCOMPARE(snapshot(many), before);
        clean(other);
    }
    void failsMidway_data() { whole_data(); }
    void failsMidway()
    {
        QFETCH(bool, move);
        QFETCH(bool, across);
        if (move && !across) QSKIP("A rename does not read the files");
        const auto folder = across ? other : here;
        QVERIFY(put(from + "/ok", "fine") && !::mkdir(from + "/dir", 0755) && put(from + "/dir/a", "a") && put(from + "/dir/secret", "s", 0000));
        const auto before = snapshot(from + "/dir");
        const auto result = go({from + "/ok", from + "/dir"}, folder, move);
        QCOMPARE(result.code, Code::Denied);
        QCOMPARE(result.name, QByteArray("secret"));
        QCOMPARE(snapshot(from + "/dir"), before);
        QVERIFY(!exists(folder + "/dir"));
        QCOMPARE(snapshot(folder).size(), 1 + result.finished);
        QVERIFY(exists(from + "/ok") || exists(folder + "/ok"));
    }
    void lockedSource() // 只读目录里的内容删不掉，跨磁盘移动要在复制前拒绝
    {
        QVERIFY(grow(from + "/tree", true));
        const auto before = snapshot(from);
        QCOMPARE(go({from + "/tree"}, other, true).code, Code::Denied);
        QCOMPARE(snapshot(from), before);
        clean(other);
        QVERIFY(put(from + "/f", "x") && !::chmod(from, 0555));
        QCOMPARE(go({from + "/f"}, other, true).code, Code::Denied);
        QVERIFY(exists(from + "/f"));
        clean(other);
    }
    void changedWhileMoving()
    {
        const auto tree = from + "/tree";
        QVERIFY(!::mkdir(tree, 0755) && put(tree + "/log", "start\n"));
        for (int i = 0; i < 300; ++i) QVERIFY(put(tree + '/' + QByteArray::number(i), "x"));
        std::atomic<bool> stop {false};
        std::atomic<int> written {0};
        const std::unique_ptr<QThread> writer(QThread::create([&] {
            const int fd = ::open(tree + "/log", O_WRONLY | O_APPEND);
            while (!stop) written += int(::write(fd, "more\n", 5) == 5);
            ::close(fd);
        }));
        writer->start();
        QTRY_VERIFY(written > 0);
        const auto result = go({tree}, other, true);
        stop = true;
        writer->wait();
        QCOMPARE(result.code, Code::Changed);
        QCOMPARE(result.name, QByteArray("log"));
        QCOMPARE(QFile(QFile::decodeName(tree + "/log")).size(), 6 + qint64(written) * 5);
        QCOMPARE(snapshot(tree).size(), 302);
        clean(other);
        QCOMPARE(go({tree}, other, true).code, Code::Done); // 停止写入后可以移动
        QVERIFY(!exists(tree));
        QCOMPARE(QFile(QFile::decodeName(other + "/tree/log")).size(), 6 + qint64(written) * 5);
    }
    void addedWhileMoving() // 扫描之后新出现的文件不能跟着删掉
    {
        const auto tree = from + "/tree";
        QVERIFY(!::mkdir(tree, 0755));
        for (int i = 0; i < 800; ++i) QVERIFY(put(tree + '/' + QByteArray::number(i), "x"));
        std::atomic<bool> stop {false};
        const std::unique_ptr<QThread> writer(QThread::create([&] {
            while (!stop) {
                const auto names = QDir(QFile::decodeName(other)).entryList({u".linuxshun-*"_s}, QDir::Dirs | QDir::Hidden);
                if (!names.isEmpty()) { put(tree + "/late", "new"); return; }
            }
        }));
        writer->start();
        const auto result = go({tree}, other, true);
        stop = true;
        writer->wait();
        QCOMPARE(result.code, Code::Kept);
        QVERIFY(exists(tree + "/late"));
        QCOMPARE(snapshot(other + "/tree").size(), 801);
    }
    void cancel_data() { whole_data(); }
    void cancel()
    {
        QFETCH(bool, move);
        QFETCH(bool, across);
        const auto folder = across ? other : here;
        const auto tree = from + "/tree";
        QVERIFY(!::mkdir(tree, 0755));
        for (int i = 0; i < 1500; ++i) QVERIFY(put(tree + '/' + QByteArray::number(i), "x"));
        const auto before = snapshot(tree);
        const std::unique_ptr<GCancellable, decltype(&g_object_unref)> stop(g_cancellable_new(), g_object_unref);
        g_cancellable_cancel(stop.get());
        QCOMPARE(go({tree}, folder, move, stop.get()).code, Code::Cancelled);
        QCOMPARE(snapshot(tree), before);
        clean(folder);
        if (move && !across) return; // 改名是一步完成的
        g_cancellable_reset(stop.get());
        std::atomic<bool> seen {false};
        const std::unique_ptr<QThread> user(QThread::create([&] {
            QElapsedTimer limit;
            limit.start();
            while (limit.elapsed() < 5000) {
                const QDir dir(QFile::decodeName(folder));
                if (const auto names = dir.entryList({u".linuxshun-*"_s}, QDir::Dirs | QDir::Hidden); !names.isEmpty()
                    && !QDir(dir.filePath(names.first() + u"/tree"_s)).isEmpty()) {
                    seen = true;
                    g_cancellable_cancel(stop.get());
                    return;
                }
            }
        }));
        user->start();
        const auto result = go({tree}, folder, move, stop.get());
        user->wait();
        QVERIFY(seen);
        QCOMPARE(result.code, Code::Cancelled);
        QCOMPARE(snapshot(tree), before);
        clean(folder);
    }
    void intoItself()
    {
        QVERIFY(!::mkdir(from + "/a", 0755) && !::mkdir(from + "/a/b", 0755) && put(from + "/a/x", "x") && !::symlink("a/b", from + "/alias"));
        const auto before = snapshot(from);
        for (const bool move : {false, true})
            for (const auto* folder : {"/a", "/a/b", "/alias", "/a/b/"})
                QCOMPARE(go({from + "/a"}, from + folder, move).code, Code::Inside);
        QCOMPARE(snapshot(from), before);
    }
    void nestedMount()
    {
        const auto tree = base + "/holder";
        const auto before = snapshot(tree);
        QVERIFY(exists(tree + "/mounted/precious"));
        const auto refused = go({tree}, other, true);
        QCOMPARE(refused.code, Code::Mounted);
        QCOMPARE(refused.name, QByteArray("holder"));
        QCOMPARE(go({tree + "/mounted"}, here, true).code, Code::Busy);
        QCOMPARE(snapshot(tree), before);
        clean(other);
        clean(here);
        QCOMPARE(go({tree}, other, false).code, Code::Done);
        QCOMPARE(snapshot(other + "/holder"), before);
        QCOMPARE(snapshot(tree), before);
    }
    void special()
    {
        QVERIFY(!::mkdir(from + "/d", 0755) && put(from + "/d/x", "x") && !::mkfifo(from + "/d/pipe", 0600));
        const auto before = snapshot(from);
        QCOMPARE(go({from + "/d"}, other, false).code, Code::Special);
        QCOMPARE(go({from + "/d"}, other, true).code, Code::Special);
        QCOMPARE(go({from + "/missing"}, here, true).code, Code::Missing);
        QCOMPARE(snapshot(from), before);
        clean(other);
        QCOMPARE(go({from + "/d"}, here, true).code, Code::Done); // 同一磁盘改名不受影响
    }
    void nestedSources() // 外层和里层一起选中
    {
        QVERIFY(!::mkdir(from + "/a", 0755) && !::mkdir(from + "/a/b", 0755) && put(from + "/a/b/x", "x") && put(from + "/a/y", "y"));
        QCOMPARE(go({from + "/a", from + "/a/b"}, other, true).code, Code::Done);
        QVERIFY(exists(other + "/a/y") && exists(other + "/b/x") && !exists(from + "/a"));
    }
    // 与原先使用的 kioclient 对照：结果相同，冲突时都不覆盖。
    void sameAsKio()
    {
        const auto kio = QStandardPaths::findExecutable(u"kioclient"_s);
        if (kio.isEmpty()) QSKIP("kioclient is not installed");
        const auto ask = [&](const QString& action, const QByteArrayList& sources, const QByteArray& folder) {
            QStringList args {u"--noninteractive"_s, action};
            for (const auto& source : sources) args << QUrl::fromLocalFile(QFile::decodeName(source)).toString(QUrl::FullyEncoded);
            args << QUrl::fromLocalFile(QFile::decodeName(folder + '/')).toString(QUrl::FullyEncoded);
            QProcess process;
            process.setStandardErrorFile(QFile::decodeName(base + "/kio.log"));
            process.start(kio, args);
            return process.waitForFinished(8000) && process.exitStatus() == QProcess::NormalExit && !process.exitCode();
        };
        // 不含非 UTF-8 文件名，KIO 会改写它。
        const auto tree = from + "/tree";
        QVERIFY(!::mkdir(tree, 0755) && !::mkdir(tree + "/sub", 0750) && put(tree + "/sub/中文 100%#.txt", "text") && put(tree + "/run", "x", 0755)
            && !::symlink("run", tree + "/link") && !::symlink("/nowhere", tree + "/dangling"));
        for (const auto* name : {"/sub/中文 100%#.txt", "/run"}) age(tree + name);
        const auto contents = [](const QByteArray& path) {
            // KIO 按 umask 新建目录，会放宽私有目录的权限；这里保留原权限和时间，不参与比较。
            auto rows = snapshot(path);
            for (auto& row : rows) if (const auto mode = row.indexOf(" 40"); mode >= 0) row.truncate(mode + 3);
            return rows;
        };
        QVERIFY(!::mkdir(here + "/kio", 0755) && !::mkdir(here + "/ours", 0755));
        QVERIFY(ask(u"copy"_s, {tree}, here + "/kio"));
        QVERIFY(go({tree}, here + "/ours", false));
        QCOMPARE(contents(here + "/ours/tree"), contents(here + "/kio/tree"));
        for (const auto* side : {"/kio", "/ours"}) {
            const auto before = snapshot(here + side);
            const bool refused = side == QByteArrayView("/kio") ? !ask(u"copy"_s, {tree + "/run", tree}, here + side)
                                                                : !go({tree + "/run", tree}, here + side, false);
            QVERIFY(refused);
            QCOMPARE(snapshot(here + side + QByteArray("/tree")).size(), before.size() - 1);
        }
        QVERIFY(!::mkdir(other + "/kio", 0755) && !::mkdir(other + "/ours", 0755));
        QVERIFY(ask(u"move"_s, {here + "/kio/tree"}, other + "/kio"));
        QVERIFY(go({here + "/ours/tree"}, other + "/ours", true));
        QCOMPARE(contents(other + "/ours/tree"), contents(other + "/kio/tree"));
        QVERIFY(!exists(here + "/ours/tree") && !exists(here + "/kio/tree"));
    }
};
QTEST_GUILESS_MAIN(TransferTest)
#include "TransferTest.moc"
