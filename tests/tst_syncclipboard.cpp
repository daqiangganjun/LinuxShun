#include "ClipboardWin.h"
#include "Clipboard.h"
#include <QCoreApplication>
#include <QDir>
#include <QTest>
#include <sys/socket.h>
#include <sys/un.h>
#include <csignal>

namespace {
int waylandConnections()
{
    const auto socket=qgetenv("XDG_RUNTIME_DIR")+'/'+qgetenv("WAYLAND_DISPLAY");
    int count=0;
    for (const auto& file:QDir(QStringLiteral("/proc/self/fd")).entryList(QDir::AllEntries|QDir::System)) {
        bool ok=false;
        const int fd=file.toInt(&ok);
        sockaddr_un peer{};
        socklen_t length=sizeof peer;
        if (ok && !getpeername(fd,reinterpret_cast<sockaddr*>(&peer),&length) &&
            peer.sun_family==AF_UNIX && socket==peer.sun_path) ++count;
    }
    return count;
}
QMap<QString,qint64> switches()
{
    QMap<QString,qint64> result;
    const QDir tasks(QStringLiteral("/proc/self/task"));
    for (const auto& tid:tasks.entryList(QDir::Dirs|QDir::NoDotAndDotDot)) {
        QFile file(tasks.filePath(tid+QStringLiteral("/status")));
        if (!file.open(QIODevice::ReadOnly)) continue;
        for (auto& line:file.readAll().split('\n'))
            if (line.startsWith("voluntary_ctxt_switches:")) result[tid]=line.split(':').last().trimmed().toLongLong();
    }
    return result;
}
}

class TestSyncClipboard:public QObject {
    Q_OBJECT
private slots:
    void idle_data()
    {
        QTest::addColumn<bool>("enabled");
        QTest::newRow("disabled")<<false;
        QTest::newRow("enabled")<<true;
    }
    void idle()
    {
        QFETCH(bool,enabled);
        const auto previous=switches();
        const auto baseline=waylandConnections();
        shunsync::ClipboardWin clipboard([](auto){},[](auto){});
        clipboard.setWatching(enabled);
        QVERIFY(clipboard.start());
        QTest::qWait(300);
        const auto before=switches();
        timespec start{},end{};
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&start);
        std::this_thread::sleep_for(std::chrono::seconds(2));
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&end);
        const auto after=switches();
        qint64 wakeups=0;
        for (auto it=before.cbegin();it!=before.cend();++it)
            if (!previous.contains(it.key()) && after.contains(it.key())) wakeups+=after[it.key()]-it.value();
        const double seconds=end.tv_sec-start.tv_sec+(end.tv_nsec-start.tv_nsec)*1e-9;
        qInfo("Clipboard enabled=%d idle=2s voluntary switches=%lld CPU=%.5f%%",enabled,
            static_cast<long long>(wakeups),seconds*50);
        QCOMPARE(wakeups,0);
        QCOMPARE(waylandConnections(),baseline+int(enabled));
        clipboard.stop();
        QCOMPARE(waylandConnections(),baseline);
    }

    void changesOnlyWhileWatching()
    {
        using namespace ws::capture;
        std::atomic_int copies=0;
        std::atomic_bool correct=false;
        std::atomic_bool linked=false;
        shunsync::ClipboardWin clipboard([&](shunsync::Copied data){correct=data.text=="new";++copies;},[](auto){},
            [&]{return linked.load();});
        const auto baseline=waylandConnections();
        QVERIFY(copyText(QStringLiteral("before")));
        clipboard.setWatching(false);
        QVERIFY(clipboard.start());
        clipboard.setWatching(true);
        QTest::qWait(150);
        QCOMPARE(waylandConnections(),baseline);
        linked=true;
        clipboard.setWatching(true);
        QTRY_COMPARE(waylandConnections(),baseline+1);
        QTest::qWait(150);
        QCOMPARE(copies.load(),0);
        QVERIFY(copyText(QStringLiteral("new")));
        QTRY_COMPARE(copies.load(),1);
        QVERIFY(correct);
        QVERIFY(clipboard.putText("own","peer"));
        QTest::qWait(100);
        QVERIFY(clipboard.putSecret("secret"));
        QTest::qWait(100);
        QCOMPARE(copies.load(),1);
        clipboard.setWatching(false);
        QTRY_COMPARE(waylandConnections(),baseline);
        QVERIFY(copyText(QStringLiteral("paused")));
        clipboard.setWatching(true);
        QTRY_COMPARE(waylandConnections(),baseline+1);
        QTest::qWait(150);
        QCOMPARE(copies.load(),1);
        QVERIFY(copyText(QStringLiteral("new")));
        QTRY_COMPARE(copies.load(),2);
        linked=false;
        clipboard.setWatching(true);
        QTRY_COMPARE(waylandConnections(),baseline);
        clipboard.stop();
    }
};

int main(int argc,char** argv)
{
    std::signal(SIGPIPE,SIG_IGN);
    QCoreApplication app(argc,argv);
    if (!qEnvironmentVariableIsSet("WINSHUN_NESTED") || qgetenv("WAYLAND_DISPLAY")!="wayland-nested") return 2;
    if (argc==3 && app.arguments()[1]==QStringLiteral("--clipboard-owner"))
        return ws::capture::serveClipboard(app.arguments()[2]);
    TestSyncClipboard tests;
    return QTest::qExec(&tests,argc,argv);
}

#include "tst_syncclipboard.moc"
