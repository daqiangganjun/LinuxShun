#include "McpClients.h"
#include "PipeServer.h"
#include "Pipe.h"
#include "Socket.h"
#include "ClientJson.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <thread>

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
std::atomic_bool foreignClient=false,foreignServer=false;
const auto mainThread=std::this_thread::get_id();
}

// 仍然走真实的 accept/connect。只替换内核应答的 UID，避免在机器上切换用户。
extern "C" int __real_getsockopt(int,int,int,void*,socklen_t*);
extern "C" int __wrap_getsockopt(int fd,int level,int opt,void* value,socklen_t* len)
{
    auto result=__real_getsockopt(fd,level,opt,value,len);
    if (!result && level==SOL_SOCKET && opt==SO_PEERCRED && *len==sizeof(ucred)) {
        if (std::this_thread::get_id()==mainThread ? foreignServer.load() : foreignClient.load())
            ++static_cast<ucred*>(value)->uid;
    }
    return result;
}

class AccessTest : public QObject {
    Q_OBJECT
private slots:
    void endpointChecks()
    {
        const auto name=L"isolation";
        std::atomic_int connected{0},messages{0};
        pipe::Server server(name,{.connected=[&](auto){++connected;},
            .line=[&](auto,auto){++messages;}});
        pipe::LineClient c;
        QVERIFY(!c.connect(name,100));
        QVERIFY(server.start());
        const auto path=pipe::endpoint(name);
        struct stat st{};
        QVERIFY(!lstat(path.constData(),&st));
        QVERIFY(S_ISSOCK(st.st_mode) && (st.st_mode&0777)==0600 && st.st_uid==getuid());
        foreignClient=true;
        QVERIFY(c.connect(name,100));
        c.write("hello\n");
        std::string result;
        QVERIFY(!c.readLine(result,500));
        QVERIFY(!c.timedOut());
        QCOMPARE(connected.load(),0);
        QCOMPARE(messages.load(),0);
        foreignClient=false;
        foreignServer=true;
        QVERIFY(!c.connect(name,100));
        foreignServer=false;
        QVERIFY(c.connect(name,100));
        QVERIFY(c.write("hello\n"));
        QTRY_COMPARE(messages.load(),1);
        server.stop();
        QVERIFY(!QFile::exists(QString::fromUtf8(path)));
        QVERIFY(!c.connect(name,100));
        QVERIFY(!c.readLine(result,100));
    }
    void noImpersonation()
    {
        // 同 UID、同路径但不是安装目录中的 WinShun。
        pipe::Server server(pipe::defaultName(),{});
        QVERIFY(server.start());
        pipe::LineClient c;
        QVERIFY(!c.connect(pipe::defaultName(),100));
    }
    void jsonComments()
    {
        const QByteArray original=R"({
            // editor comment
            "servers":{"other":{"url":"other-service"}, "linuxshun":{"old":true},},
            "editor.fontSize":14,
        })";
        auto expected=QJsonDocument::fromJson(clientjson::plain(original,true)).object();
        auto group=expected[u"servers"].toObject();
        QJsonObject entry{{u"command"_s,u"LinuxShun"_s}};
        group[u"linuxshun"_s]=QJsonObject{{u"command"_s,u"LinuxShun"_s},{u"old"_s,true}};
        expected[u"servers"_s]=group;
        auto exact=original;
        exact.replace("{\"old\":true}","{\"command\":\"LinuxShun\",\"old\":true}");
        QCOMPARE(clientjson::patch(original,u"servers"_s,entry,expected),exact);
    }
    void clients()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("HOME",dir.path().toUtf8());
        qputenv("PATH",dir.path().toUtf8());
        qputenv("XDG_CONFIG_HOME",dir.filePath(u"config"_s).toUtf8());
        qputenv("CLAUDE_CONFIG_DIR",dir.filePath(u"claude-code"_s).toUtf8());
        const auto detected=mcpclients::detect();
        QCOMPARE(detected.size(),4u);
        for (const auto& client:detected) {
            QVERIFY(client.configPath.startsWith(dir.path()+u'/'));
            const auto key=client.id==u"vscode"?u"servers"_s:u"mcpServers"_s;
            const auto other=QJsonObject{{u"command"_s,u"other"_s}};
            const auto config=QJsonObject{{u"theme"_s,42},{key,QJsonObject{{u"other"_s,other}}}};
            const auto original=QJsonDocument(config).toJson();
            QFile f(client.configPath);
            QVERIFY(QDir().mkpath(QFileInfo(f).absolutePath()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(original),original.size());
            f.close();
            std::optional<mcpclients::Result> answer;
            auto apply=[&] {
                answer.reset();
                mcpclients::connect(client.id,this,[&](auto result){answer=result;});
                QTRY_VERIFY(answer.has_value());
            };
            apply();
            QVERIFY2(answer && answer->ok,qPrintable(client.id));
            QFile backup(client.configPath+u".bak");
            QVERIFY(backup.open(QIODevice::ReadOnly));
            QCOMPARE(backup.readAll(),original);
            QCOMPARE(backup.permissions() & (QFile::ReadOther|QFile::WriteOther|QFile::ReadGroup|QFile::WriteGroup),QFile::Permissions{});
            QVERIFY(f.open(QIODevice::ReadOnly));
            auto parsed=QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            QCOMPARE(parsed[u"theme"].toInt(),42);
            const auto servers=parsed[key].toObject();
            QCOMPARE(servers[u"other"].toObject(),other);
            QCOMPARE(servers[u"linuxshun"].toObject()[u"command"].toString(),mcpclients::relayPath());
            QVERIFY(f.open(QIODevice::WriteOnly|QIODevice::Truncate));
            f.write("{invalid");
            f.close();
            apply();
            QVERIFY(answer && !answer->ok);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(),QByteArray("{invalid"));
        }
    }
};
QTEST_GUILESS_MAIN(AccessTest)
#include "Access.moc"
