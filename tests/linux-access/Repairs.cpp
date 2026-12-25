#include "McpClients.h"
#include "McpTools.h"
#include "IndexService.h"
#include "IsoTime.h"
#include "Socket.h"
#include "ScreenFiles.h"
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

using namespace Qt::StringLiterals;
using namespace ws;
using namespace ws::mcp;

namespace {
QByteArray stalled, changed;
QSemaphore entered, resumeIo, returned;
std::atomic_bool onGui=false;
std::atomic_int elapsed=0;
auto gui=std::this_thread::get_id();
void stall()
{
    onGui=std::this_thread::get_id()==gui;
    entered.release();
    resumeIo.tryAcquire(1,1400);
    returned.release();
}
void writeFile(const QString& path,const QByteArray& data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(data),data.size());
}
QByteArray readFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
}

// 仅在本进程的静态库边界模拟访问网络目录时挂起，或客户端在备份落盘时另写配置。
extern "C" QString __real__ZNK9QFileInfo17canonicalFilePathEv(const QFileInfo*);
extern "C" QString __wrap__ZNK9QFileInfo17canonicalFilePathEv(const QFileInfo* info)
{
    if (!stalled.isEmpty() && info->filePath().toUtf8()==stalled) stall();
    return __real__ZNK9QFileInfo17canonicalFilePathEv(info);
}
extern "C" int __real__ZN2ws5posix8openPathERK10QByteArrayij(const QByteArray&,int,mode_t);
extern "C" int __wrap__ZN2ws5posix8openPathERK10QByteArrayij(const QByteArray& path,int flags,mode_t mode)
{
    if (!stalled.isEmpty() && path==stalled && !(flags&O_PATH)) stall();
    return __real__ZN2ws5posix8openPathERK10QByteArrayij(path,flags,mode);
}
extern "C" int __real_clock_gettime(clockid_t,timespec*);
extern "C" int __wrap_clock_gettime(clockid_t clock,timespec* result)
{
    auto rc=__real_clock_gettime(clock,result);
    if (!rc && clock==CLOCK_BOOTTIME) result->tv_sec+=elapsed.load();
    return rc;
}
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int fd)
{
    const int code=__real_fsync(fd);
    if (!changed.isEmpty()) writeFile(QString::fromUtf8(std::exchange(changed,{})),R"({"newer":true})");
    return code;
}

class Repairs : public QObject {
    Q_OBJECT
    QTemporaryDir home;
    QString path(const QString& id)
    {
        for (const auto& client:mcpclients::detect())
            if (client.id==id && client.configPath.startsWith(home.path()+u'/')) return client.configPath;
        return {};
    }
    std::optional<mcpclients::Result> answer;
    void apply(const QString& id)
    {
        answer.reset();
        mcpclients::connect(id,this,[this](auto r){ answer=r; });
        QTRY_VERIFY_WITH_TIMEOUT(answer.has_value(),3000);
    }
private slots:
    void initTestCase()
    {
        QVERIFY(home.isValid());
        qputenv("HOME",home.path().toUtf8());
        qputenv("XDG_CONFIG_HOME",home.path().toUtf8());
        qputenv("CLAUDE_CONFIG_DIR",home.path().toUtf8());
        qputenv("PATH",home.path().toUtf8());
    }
    void claudeCommand()
    {
        auto bin=home.filePath(u"claude"_s);
        writeFile(bin,R"(#!/bin/sh
echo "$@" >> "$HOME/calls"
if [ -f "$HOME/fail" ]; then exit 9; fi
exit 0
)");
        QVERIFY(QFile::setPermissions(bin,QFile::ReadOwner|QFile::ExeOwner));
        const auto cleanup=qScopeGuard([&]{ QFile::remove(bin); });
        const auto file=path(u"claude-code"_s);
        QVERIFY(!file.isEmpty());
        const QByteArray old=R"({"mcpServers":{"linuxshun":{"command":"old","args":[]}},"other":3})";
        writeFile(file,old);
        apply(u"claude-code"_s);
        QVERIFY(answer && answer->ok);
        const auto calls=readFile(home.filePath(u"calls"_s));
        QVERIFY2(calls.startsWith("mcp remove -s user linuxshun\nmcp add --scope user linuxshun -- "),calls);
        QVERIFY(calls.contains(mcpclients::relayPath().toUtf8()));
        QCOMPARE(readFile(file),old);
        QCOMPARE(readFile(file+u".bak"),old);
        writeFile(home.filePath(u"fail"_s),"1");
        apply(u"claude-code"_s);
        QVERIFY(answer && !answer->ok);
        QCOMPARE(readFile(file),old);
        const QByteArray custom=R"({"mcpServers":{"linuxshun":{"command":"prev","env":{"custom":"value"}}}})";
        writeFile(file,custom);
        const auto before=readFile(home.filePath(u"calls"_s));
        apply(u"claude-code"_s);
        QVERIFY(answer && !answer->ok);
        QCOMPARE(readFile(file),custom);
        QCOMPARE(readFile(home.filePath(u"calls"_s)),before);
    }
    void concurrentWriter()
    {
        for (const auto& id:{u"cursor"_s,u"vscode"_s,u"claude-desktop"_s,u"claude-code"_s}) {
            const auto file=path(id);
            QVERIFY(!file.isEmpty() && QDir().mkpath(QFileInfo(file).path()));
            writeFile(file,"{}");
            changed=file.toUtf8();
            apply(id);
            changed.clear();
            QCOMPARE(readFile(file),QByteArray(R"({"newer":true})"));
            QVERIFY(answer && !answer->ok && answer->message.contains(u"重试"));
            QVERIFY(QFile::remove(file));
            changed=file.toUtf8();
            apply(id);
            changed.clear();
            QCOMPARE(readFile(file),QByteArray(R"({"newer":true})"));
            QVERIFY(answer && !answer->ok && answer->message.contains(u"重试"));
        }
    }
    void keepFields()
    {
        const auto file=path(u"vscode"_s);
        QVERIFY(!file.isEmpty() && QDir().mkpath(QFileInfo(file).path()));
        QByteArray old=R"({"servers":{"linuxshun":{
            "command" : "prev", /* keep inside */
            "args": [/*keep args*/], "env":{"A":"1"}, "custom":[{"b":2}],
        }}})";
        writeFile(file,old);
        apply(u"vscode"_s);
        QVERIFY(answer && answer->ok);
        const auto data=readFile(file);
        QVERIFY(data.contains(mcpclients::relayPath().toUtf8()));
        QVERIFY(data.contains("--start-linuxshun"));
        QVERIFY(!data.contains("\"type\""));
        QVERIFY(data.contains("/* keep inside */") && data.contains("/*keep args*/"));
        QVERIFY(data.contains(R"("env":{"A":"1"}, "custom":[{"b":2}])"));
        apply(u"vscode"_s);
        QVERIFY(answer && answer->ok);
        QCOMPARE(readFile(file),data);
    }
    void customArguments()
    {
        const auto file=path(u"cursor"_s);
        QVERIFY(!file.isEmpty() && QDir().mkpath(QFileInfo(file).path()));
        const QByteArray custom=R"({"mcpServers":{"linuxshun":{"command":"old","args":["--mine","x"]}}})";
        writeFile(file,custom);
        apply(u"cursor"_s);
        QVERIFY(answer && !answer->ok && answer->message.contains(u"参数"));
        QCOMPARE(readFile(file),custom);
    }
    void asyncExclusion()
    {
        const auto root=home.filePath(u"hidden"_s);
        QVERIFY(QDir().mkpath(root));
        const auto alias=home.filePath(u"alias"_s);
        QVERIFY(QFile::link(root,alias));
        auto unlink=qScopeGuard([&]{ QFile::remove(alias); });
        IndexService index(home.filePath(u"policy-index"_s),IndexService::Options{});
        ToolHost host(Services{.index=&index});
        Policy policy;
        policy.excludedPaths={alias};
        stalled=alias.toUtf8();
        QElapsedTimer t;
        t.start();
        host.setPolicy(policy);
        const auto ms=t.elapsed();
        QVERIFY(entered.tryAcquire(1,1500));
        std::optional<ToolResult> result;
        host.call(1,u"test"_s,u"get_file_info"_s,{{u"path"_s,root}},[&](auto r){result=r;});
        QTest::qWait(20);
        QVERIFY(!result);
        resumeIo.release();
        QVERIFY(returned.tryAcquire(1,1500));
        resumeIo.tryAcquire();
        stalled.clear();
        QTRY_VERIFY(result);
        QVERIFY(result->isError && result->errorCode==u"not_found");
        QTRY_VERIFY(!host.excluded(home.filePath(u"public"_s)));
        QVERIFY(host.excluded(root+u"/file"));
        QVERIFY2(!onGui && ms<400,qPrintable(QString::number(ms)));
    }
    void stalledShutdown()
    {
        auto service=std::make_unique<IndexService>(home.filePath(u"index"_s),IndexService::Options{});
        auto host=std::make_unique<ToolHost>(Services{.index=service.get()});
        const auto file=home.filePath(u"stall"_s);
        writeFile(file,"content");
        stalled=file.toUtf8();
        bool replied=false;
        host->call(1,u"test"_s,u"get_file_info"_s,{{u"path"_s,file}},[&](ToolResult){replied=true;});
        QVERIFY(entered.tryAcquire(1,1500));
        QElapsedTimer timer;
        timer.start();
        host.reset();
        auto ms=timer.elapsed();
        service.reset();
        resumeIo.release();
        QVERIFY(returned.tryAcquire(1,1600));
        resumeIo.tryAcquire();
        stalled.clear();
        QTest::qWait(80);
        QVERIFY(!replied);
        QVERIFY2(ms<400,qPrintable(QString::number(ms)));
    }
    void timestamp()
    {
        IndexService index(home.filePath(u"times"_s),IndexService::Options{});
        ToolHost host(Services{.index=&index});
        auto file=home.filePath(u"known.txt"_s);
        writeFile(file,"time");
        timespec times[2]={{1711112345,100000000},{1722223456,999999999}};
        QVERIFY(!utimensat(AT_FDCWD,QFile::encodeName(file).constData(),times,0));
        std::optional<ToolResult> result;
        host.call(1,u"test"_s,u"get_file_info"_s,{{u"path"_s,file}},[&](auto r){result=r;});
        QTRY_VERIFY(result);
        QCOMPARE(result->structured[u"modified"],isoTime(times[1].tv_sec));
        QCOMPARE(result->structured[u"accessed"],isoTime(times[0].tv_sec));
    }
    void screenshotReadWindow()
    {
        const auto restore=qScopeGuard([]{ elapsed=0; });
        QString first,last;
        {
            ScreenFiles files;
            first=files.save("first");
            QVERIFY(QFile::exists(first));
            for (int i=1;i<16;++i) QVERIFY(!files.save("sample").isEmpty());
            QVERIFY(files.save("full").isEmpty());
            QCOMPARE(readFile(first),QByteArray("first"));
            elapsed=31;
            last=files.save("latest");
            QVERIFY(!QFile::exists(first));
            QCOMPARE(readFile(last),QByteArray("latest"));
        }
        QVERIFY(!QFile::exists(last));
    }
    void screenshotBytes()
    {
        const auto source=home.filePath(u"too-large.png"_s);
        QFile file(source);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(64LL*1024*1024+1));
        file.close();
        Services services;
        services.tempFolder=home.filePath(u"limited"_s);
        services.screenshots=[&](const QString&,int){
            return std::vector<ScreenshotSummary>{{1,1,2,2,{},source}};
        };
        ToolHost host(std::move(services));
        host.setPolicy(Policy{.allowClipboard=true,.captureEnabled=true});
        QJsonObject row;
        host.call(1,u"test"_s,u"screenshot_history"_s,{},[&](ToolResult result) {
            row=result.structured[u"items"].toArray().first().toObject();
        });
        QVERIFY(!row.contains(u"image_path") && row.contains(u"note"));
    }
    void boundedPictures()
    {
        auto source=home.filePath(u"source.png"_s);
        writeFile(source,"sample");
        Services services;
        services.tempFolder=home.filePath(u"history"_s);
        int id=0;
        services.screenshots=[&](const QString&,int){
            return std::vector<ScreenshotSummary>{{++id,1,2,2,{},source}};
        };
        const QDir folder(services.tempFolder);
        auto host=std::make_unique<ToolHost>(std::move(services));
        host->setPolicy(Policy{.allowClipboard=true,.captureEnabled=true});
        QString first;
        for(int i=0;i<25;++i)
            host->call(i,u"test"_s,u"screenshot_history"_s,{},[&](ToolResult result){
                if (!i) first=result.structured[u"items"].toArray().first().toObject()[u"image_path"].toString();
            });
        QVERIFY(QFile::exists(first));
        QCOMPARE(folder.entryList(QDir::Files).size(),16);
        QCOMPARE(readFile(first),QByteArray("sample"));
        host.reset();
        QVERIFY(folder.entryList(QDir::Files).empty());
        QCOMPARE(readFile(source),QByteArray("sample"));
    }
};
QTEST_GUILESS_MAIN(Repairs)
#include "Repairs.moc"
