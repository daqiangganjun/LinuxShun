// 已挂载网络目录的测试，由 mounted-test.sh 运行。MOUNT_WORK 下有 source、control，
// mnt 是 slowfs.py 的挂载点。
#include "IndexService.h"
#include "Mounted.h"
#include "RemoteFs.h"
#include "ShareReach.h"
#include "ShareLister.h"
#include "Unc.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <signal.h>

using namespace ws;
using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using State = IndexService::FolderStatus::State;

class MountedTest : public QObject {
    Q_OBJECT
    QString work = qEnvironmentVariable("MOUNT_WORK"), mnt = work + u"/mnt"_s, source = work + u"/source"_s, local = work + u"/local"_s;
    QProcess fs;
    std::unique_ptr<IndexService> service;
    std::vector<std::wstring> roots {mnt.toStdWString(), local.toStdWString()};

    static bool touch(const QString& path, const QByteArray& bytes = "x")
    {
        QFile file(path);
        return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }
    void control(const char* name, bool on) const
    {
        const auto path = work + u"/control/"_s + QLatin1StringView(name);
        QVERIFY(on ? touch(path) : QFile::remove(path));
    }
    void mount()
    {
        QFile::remove(work + u"/control/mounted"_s);
        fs.setProcessChannelMode(QProcess::ForwardedChannels);
        fs.start(u"python3"_s, {qEnvironmentVariable("SLOWFS"), source, mnt, work + u"/control"_s});
        QVERIFY(QTest::qWaitFor([&] { return QFileInfo::exists(work + u"/control/mounted"_s); }, 5000));
    }
    void unmount()
    {
        fs.terminate();
        QVERIFY(fs.waitForFinished(5000));
        QVERIFY(!mounted::lane(mnt.toStdWString()).size());
    }
    void start()
    {
        service.reset();
        IndexService::Options options;
        options.folders = roots;
        options.folderVerifyCheckMs = 200;
        options.shares.verifyEveryUnwatched = 0h;
        service = std::make_unique<IndexService>(work + u"/index"_s, options);
        service->start();
        QTRY_COMPARE_WITH_TIMEOUT(service->state(), IndexService::State::Ready, 10000);
    }
    bool has(const QString& path) const
    {
        const auto index = service->index();
        const auto lock = index->readLock();
        return index->findPath(path.toStdWString()) != kNoEntry;
    }
    IndexService::FolderStatus status(int i = 0) const { return service->folderStatuses().at(i); }
    // 挂载表变化时主程序会调用它。
    void mountsChanged() { service->refreshVolumes(); }

private slots:
    void initTestCase()
    {
        QVERIFY(!work.isEmpty());
        for (int i = 0; i < 40; ++i) QVERIFY(touch(source + u"/目录 %1/远端 %1.txt"_s.arg(i)));
        QVERIFY(touch(local + u"/本机.txt"_s));
        mount();
    }
    void cleanupTestCase()
    {
        QFile::remove(work + u"/control/hang"_s);
        if (service) service->shutdown();
        service.reset();
        if (fs.state() != QProcess::NotRunning) unmount();
    }

    void recognized()
    {
        const auto place = mounted::of((mnt + u"/目录 1"_s).toStdWString());
        QVERIFY(place && place->network);
        QCOMPARE(place->type, std::string("fuse.sshfs"));
        QVERIFY(mounted::network(mnt.toStdWString()) && !mounted::network(local.toStdWString()));
        // cifs 挂载对应的共享地址，用于打开时换成本机路径。
        mounted::setTable([] { return "1 0 0:1 /sub /mnt/n\\040s ro - cifs //NAS/docs rw\n2 0 0:2 / /mnt/dav rw - davfs https://nas:5006/dav/ rw\n"_ba; });
        QCOMPARE(QString::fromStdWString(unc::preferredOpenPath(L"\\\\nas\\docs\\sub\\a\\b.txt")), u"/mnt/n s/a/b.txt"_s);
        QCOMPARE(QString::fromStdWString(unc::preferredOpenPath(L"\\\\nas@SSL@5006\\dav\\c.txt")), u"/mnt/dav/c.txt"_s);
        QCOMPARE(QString::fromStdWString(unc::preferredOpenPath(L"\\\\nas\\other\\c.txt")), u"\\\\nas\\other\\c.txt"_s);
        mounted::setTable({});
    }

    void indexedAndVerified()
    {
        start();
        QTRY_VERIFY_WITH_TIMEOUT(has(mnt + u"/目录 39/远端 39.txt"_s) && has(local + u"/本机.txt"_s), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 5000);
        QVERIFY(status().network && !status().watching); // 定时核对，不说成实时更新
        QVERIFY(!status(1).network);
        {
            const auto index = service->index();
            const auto lock = index->readLock();
            const auto id = index->findPath((mnt + u"/目录 1/远端 1.txt"_s).toStdWString());
            QVERIFY(index->scan(id).flags & EntryFlag::Remote); // 内容索引据此不读取
        }
        QVERIFY(touch(source + u"/目录 1/新增.txt"_s) && QFile::remove(source + u"/目录 2/远端 2.txt"_s));
        service->verifyFolder(mnt.toStdWString()); // 立即核对
        QTRY_VERIFY_WITH_TIMEOUT(has(mnt + u"/目录 1/新增.txt"_s) && !has(mnt + u"/目录 2/远端 2.txt"_s), 5000);
    }

    // 服务器不应答：本机目录照常索引，查询有时限，条目保留并标明离线，恢复后继续。
    void hung()
    {
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 5000);
        control("hang", true);
        service->verifyFolder(mnt.toStdWString());
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Offline, 15000);
        QVERIFY(mounted::away((mnt + u"/目录 3"_s).toStdWString()));
        QVERIFY(service->shares().offline((mnt + u"/目录 3"_s).toStdWString()));
        QVERIFY(has(mnt + u"/目录 39/远端 39.txt"_s));
        QElapsedTimer t;
        t.start();
        QVERIFY(touch(local + u"/卡住时新增.txt"_s));
        QTRY_VERIFY_WITH_TIMEOUT(has(local + u"/卡住时新增.txt"_s), 5000);
        QVERIFY(t.elapsed() < 2000);
        // 打开文件前的确认在自己的线程里，到时就放弃。
        t.restart();
        const auto file = (mnt + u"/目录 3/远端 3.txt"_s).toStdWString();
        QCOMPARE(share::reach(share::actionSteps(file, 300ms), 300ms), share::Reach::Unreachable);
        QVERIFY(t.elapsed() < 1500);
        // 卡住期间退出不等服务器。
        t.restart();
        service->shutdown();
        service.reset();
        const auto took = t.elapsed();
        qInfo("Stopped after %lld ms", took);
        control("hang", false);
        start();
        QVERIFY2(took < 1500, QByteArray::number(took).constData());
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 10000);
        QVERIFY(has(mnt + u"/目录 39/远端 39.txt"_s));
    }

    void suddenlyEmpty()
    {
        control("empty", true);
        service->verifyFolder(mnt.toStdWString());
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Offline, 5000);
        QVERIFY(has(mnt + u"/目录 39/远端 39.txt"_s));
        control("empty", false);
        service->verifyFolder(mnt.toStdWString());
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 5000);
    }

    // 恰好在确认之后、读取之前断开：不能把记录当作都删了。反复切换来撞这个空当。
    void emptiedBetweenLookAndRead()
    {
        for (int i = 0; i < 25; ++i) {
            service->verifyFolder(mnt.toStdWString());
            QTest::qWait(i % 7);
            control("empty", true);
            QTest::qWait(30);
            QVERIFY2(has(mnt + u"/目录 39/远端 39.txt"_s), QByteArray::number(i).constData());
            control("empty", false);
            QTest::qWait(10);
        }
        service->verifyFolder(mnt.toStdWString());
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 5000);
    }

    // 卸载后挂载点是一个空目录。重启后仍要认得出来。
    void unmountedAndBack()
    {
        unmount();
        QVERIFY(QDir(mnt).isEmpty());
        mountsChanged();
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Offline, 5000);
        QVERIFY(has(mnt + u"/目录 39/远端 39.txt"_s));
        QCOMPARE(share::reach(share::actionSteps((mnt + u"/目录 3/远端 3.txt"_s).toStdWString(), 300ms), 300ms), share::Reach::Unreachable);
        service->shutdown();
        mounted::setRoots({}); // 如同新的进程
        mounted::setAway({});
        start();
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Offline, 5000);
        QVERIFY(status().network && has(mnt + u"/目录 39/远端 39.txt"_s));
        QVERIFY(touch(source + u"/目录 5/离线时新增.txt"_s));
        mount();
        mountsChanged();
        QTRY_COMPARE_WITH_TIMEOUT(status().state, State::Ready, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(has(mnt + u"/目录 5/离线时新增.txt"_s), 5000);
    }
};
QTEST_GUILESS_MAIN(MountedTest)
#include "MountedTest.moc"
