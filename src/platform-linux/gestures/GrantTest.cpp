#include "Grant.h"
#include "Takeover.h"
#include <QDir>
#include <QFile>
#include <QJSEngine>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <sys/stat.h>
#include <unistd.h>

using namespace mouse::grant;
using namespace Qt::StringLiterals;

class GrantTest final : public QObject {
    Q_OBJECT
    const std::string helper=std::string(64,'a'),device="pci-0000:00:14.0-usb-0:2:1.0|usb-0000:00:14.0-2/input0|Mouse||input:b0003";
    static QByteArray read(const std::string& path)
    {
        QFile file(QString::fromStdString(path));
        return file.open(QIODevice::ReadOnly)?file.readAll():QByteArray();
    }
private slots:
    void tokenBindsUserHelperAndDevice()
    {
        const auto base=token(1000,helper,device);
        QVERIFY(validToken(base));
        QCOMPARE(token(1000,helper,device),base);
        QVERIFY(token(1001,helper,device)!=base);
        QVERIFY(token(1000,std::string(64,'b'),device)!=base);
        auto other=device;
        other.replace(other.find("-2/"),3,"-3/");
        QVERIFY(token(1000,helper,other)!=base);
        QVERIFY(token(1000,"",device).empty());
        QVERIFY(token(1000,helper,"").empty());
    }
    void hostileInputNeverReachesTheRule()
    {
        const auto good=token(1000,helper,device);
        for (const char* name:{"","a\"b","a\\","a b","a\nb","a'b","x\");polkit.addRule(","1abc","-a","é"})
            QVERIFY2(ruleText(name,good).empty(),name);
        for (const std::string& value:{std::string(),std::string(63,'a'),std::string(64,'A'),std::string(63,'a')+"\""})
            QVERIFY(ruleText("tester",value).empty());
        QVERIFY(!ruleText("first.last@corp-1_x",good).empty());
    }
    void ruleAllowsOnlyTheExactCommands()
    {
        const auto value=token(1000,helper,device);
        QJSEngine js;
        js.evaluate(u"var rule; var polkit={Result:{YES:'yes'}, addRule:function(f){rule=f}};"_s);
        const auto loaded=js.evaluate(QString::fromStdString(ruleText("tester",value)));
        QVERIFY2(!loaded.isError(),qPrintable(loaded.toString()));
        js.evaluate(u"function ask(id,program,user,line,name,local,active){"
            "var v={program:program,user:user,command_line:line};"
            "return rule({id:id,lookup:function(k){return v[k]}},{user:name,local:local,active:active})===\"yes\"}"_s);
        const QString program=QString::fromLatin1(helperPath);
        const QString remembered=program+u" --remembered "_s+QString::fromStdString(value);
        struct Query { QString id=u"org.freedesktop.policykit.exec"_s,program,user=u"root"_s,line,name=u"tester"_s; bool local=true,active=true; };
        auto ask=[&](Query q) {
            return js.globalObject().property(u"ask"_s).call({q.id,q.program,q.user,q.line,q.name,q.local,q.active}).toBool();
        };
        Query ok;
        ok.program=program;
        ok.line=remembered;
        QVERIFY(ask(ok));
        auto forget=ok;
        forget.line=program+u" --forget"_s;
        QVERIFY(ask(forget));
        auto deny=[&](const char* what,auto change) {
            auto q=ok;
            change(q);
            QVERIFY2(!ask(q),what);
        };
        deny("other user",[](Query& q){q.name=u"second"_s;});
        deny("ssh",[](Query& q){q.local=false;});
        deny("inactive",[](Query& q){q.active=false;});
        deny("other action",[](Query& q){q.id=u"org.freedesktop.systemd1.manage-units"_s;});
        deny("other program",[](Query& q){q.program=u"/usr/bin/bash"_s;});
        deny("other target user",[](Query& q){q.user=u"daemon"_s;});
        deny("password path",[&](Query& q){q.line=program+u" some|device"_s;});
        deny("grant",[&](Query& q){q.line=program+u" --grant "_s+QString::fromStdString(value);});
        deny("other token",[&](Query& q){q.line=program+u" --remembered "_s+QString(64,u'0');});
        deny("trailing argument",[](Query& q){q.line+=u" x"_s;});
        deny("trailing space",[](Query& q){q.line+=u' ';});
    }
    void storeTrustsOnlyItsOwnUntouchedFiles()
    {
        QTemporaryDir dir(QDir::currentPath()+u"/grant-XXXXXX"_s);
        QVERIFY(dir.isValid());
        const auto root=dir.path().toStdString();
        const Store store{root+"/rules.d",root+"/lib/mouse-grant",getuid()};
        const Record record{helper,device};
        const auto value=token(1000,helper,device);
        QVERIFY(!write(store,1000,"tester",record));
        QVERIFY(!::mkdir(store.rules.c_str(),0750));
        QVERIFY(!recorded(store,1000));
        QVERIFY(!granted(store,1000,"tester",value));
        QVERIFY(write(store,1000,"tester",record));
        const auto rule=rulePath(store,1000);
        struct stat st{};
        QVERIFY(!stat(rule.c_str(),&st));
        QCOMPARE(st.st_mode&07777,mode_t(0644));
        QCOMPARE(read(rule),QByteArray::fromStdString(ruleText("tester",value)));
        QCOMPARE(QDir(QString::fromStdString(store.rules)).entryList(QDir::Files|QDir::Hidden).size(),1);
        QVERIFY(granted(store,1000,"tester",value));
        QVERIFY(recorded(store,1000)==record);
        QVERIFY(!granted(store,1001,"tester",value));
        QVERIFY(!granted(store,1000,"second",value));
        QVERIFY(!granted(store,1000,"tester",token(1000,helper,"other")));
        auto wrongOwner=store;
        wrongOwner.owner=getuid()+1;
        QVERIFY(!granted(wrongOwner,1000,"tester",value));
        QVERIFY(!write(wrongOwner,1000,"tester",record));

        QVERIFY(!chmod(rule.c_str(),0664));
        QVERIFY(!granted(store,1000,"tester",value));
        QVERIFY(!chmod(rule.c_str(),0644));
        QFile edit(QString::fromStdString(rule));
        QVERIFY(edit.open(QIODevice::Append));
        edit.write("\n");
        edit.close();
        QVERIFY(!granted(store,1000,"tester",value));
        // 指向内容相同文件的链接也不认，重写时换掉链接本身。
        const auto elsewhere=root+"/copy";
        QFile copy(QString::fromStdString(elsewhere));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        copy.write(QByteArray::fromStdString(ruleText("tester",value)));
        copy.close();
        QVERIFY(!chmod(elsewhere.c_str(),0644));
        QVERIFY(!unlink(rule.c_str()));
        QVERIFY(!symlink(elsewhere.c_str(),rule.c_str()));
        QVERIFY(!granted(store,1000,"tester",value));
        QVERIFY(write(store,1000,"tester",record));
        QVERIFY(!lstat(rule.c_str(),&st) && S_ISREG(st.st_mode));
        QVERIFY(granted(store,1000,"tester",value));

        QVERIFY(!chmod(store.rules.c_str(),0770));
        QVERIFY(!write(store,1000,"tester",record));
        QVERIFY(!chmod(store.rules.c_str(),0750));
        QVERIFY(forget(store,1000));
        QVERIFY(!recorded(store,1000));
        QVERIFY(!granted(store,1000,"tester",value));
        QVERIFY(forget(store,1000));
    }
    void recordIsStrictlyFormatted()
    {
        QTemporaryDir dir(QDir::currentPath()+u"/grant-XXXXXX"_s);
        const auto root=dir.path().toStdString();
        const Store store{root+"/rules.d",root+"/lib/mouse-grant",getuid()};
        QVERIFY(!::mkdir(store.rules.c_str(),0750));
        QVERIFY(!write(store,1000,"tester",{helper,"a\nb"}));
        QVERIFY(!write(store,1000,"tester",{helper,std::string(deviceLimit+1,'a')}));
        QVERIFY(write(store,1000,"tester",{helper,std::string(deviceLimit,'a')}));
        QVERIFY(recorded(store,1000));
        const auto path=QString::fromStdString(store.state+"/1000");
        const QByteArray digest(64,'a');
        for (const QByteArray& text:{QByteArray(),digest+"\n",digest+"\n\n",digest+"\ndevice",digest+"\ndev\nmore\n",
                 digest+"\ndev\r\n",QByteArray(64,'A')+"\ndevice\n",digest.left(63)+"\ndevice\n",digest+" device\n",
                 digest+"\n"+QByteArray(deviceLimit+1,'a')+"\n",digest+"\n"+QByteArray("de\0v",4)+"\n"}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));
            file.write(text);
            file.close();
            QVERIFY2(!recorded(store,1000),text.toHex().constData());
        }
    }
    void upgradeCarriesOnlyUntouchedGrants()
    {
        QTemporaryDir dir(QDir::currentPath()+u"/grant-XXXXXX"_s);
        const auto root=dir.path().toStdString();
        const Store store{root+"/rules.d",root+"/lib/mouse-grant",getuid()};
        QVERIFY(!::mkdir(store.rules.c_str(),0750));
        const std::string next(64,'b');
        auto names=[](uid_t uid){return uid==1006?std::string():"user"+std::to_string(uid);};
        for (uid_t uid=1001;uid<=1006;++uid)
            QVERIFY(write(store,uid,"user"+std::to_string(uid),{helper,device}));
        auto append=[](const std::string& path) {
            QFile file(QString::fromStdString(path));
            return file.open(QIODevice::Append) && file.write("\n")==1;
        };
        QVERIFY(append(rulePath(store,1002)));
        QVERIFY(append(store.state+"/1003"));
        QVERIFY(!unlink((store.state+"/1004").c_str()));
        QVERIFY(!unlink(rulePath(store,1005).c_str()));
        QFile other(QString::fromStdString(store.rules+"/49-other.rules"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.close();
        QCOMPARE(refresh(store,next,names),(std::vector<uid_t>{1002,1003,1004,1005,1006}));
        QVERIFY((recorded(store,1001)==Record{next,device}));
        QVERIFY(granted(store,1001,"user1001",token(1001,next,device)));
        QVERIFY(!granted(store,1001,"user1001",token(1001,helper,device)));
        QCOMPARE(QDir(QString::fromStdString(store.rules)).entryList(QDir::Files,QDir::Name),
            (QStringList{u"49-linuxshun-mouse-1001.rules"_s,u"49-other.rules"_s}));
        QCOMPARE(QDir(QString::fromStdString(store.state)).entryList(QDir::Files),QStringList{u"1001"_s});
        QVERIFY(refresh(store,next,names).empty());
        QVERIFY(refresh(store,"",names).empty());
        QVERIFY(recorded(store,1001));
    }
    void refreshIsOnlyForTheInstallScript()
    {
        QVERIFY(refreshAllowed(0,false,0));
        QVERIFY(!refreshAllowed(1000,false,1000));
        QVERIFY(!refreshAllowed(1000,false,0));
        QVERIFY(!refreshAllowed(0,true,0));
        QVERIFY(!refreshAllowed(0,false,1000));
        if (!geteuid()) QSKIP("Runs as an ordinary user");
        // 真实程序：普通用户直接执行、带 pkexec 环境执行都被拒。
        auto environment=QProcessEnvironment::systemEnvironment();
        environment.remove(u"PKEXEC_UID"_s);
        for (const bool viaPkexec:{false,true}) {
            QProcess run;
            if (viaPkexec) environment.insert(u"PKEXEC_UID"_s,QString::number(getuid()));
            run.setProcessEnvironment(environment);
            run.start(QStringLiteral(MOUSE_HELPER),{u"--refresh"_s});
            QVERIFY(run.waitForFinished(5000));
            QCOMPARE(run.exitCode(),40);
        }
    }
    // 关掉“记住授权”助手退出（52），再打开并授权后要自己接管，不靠用户点重新连接。
    void takeoverAfterGrantingAgain()
    {
        Takeover takeover;
        Situation s{.wanted=true,.running=false,.session=true,.present=true,.record="r1"};
        takeover.launched(s);
        s.running=true;
        QVERIFY(!takeover.due(s));
        s.running=false;s.record.clear();
        QVERIFY(!takeover.due(s));
        s.record="r2";
        QVERIFY(takeover.due(s));
        QVERIFY(!takeover.due(s)); // 启动失败后不在原地反复重试
        // 撤销和重新授权都发生在助手退出之前
        s.running=true;s.record="r3";
        QVERIFY(!takeover.due(s));
        s.running=false;
        QVERIFY(takeover.due(s));
    }
    void takeoverOnlyWhenTheUserWantsIt()
    {
        Takeover takeover;
        Situation s{.wanted=false,.running=false,.session=true,.present=true,.record="r"};
        QVERIFY(!takeover.due(s)); // 没选鼠标、暂停、紧急停用
        s.wanted=true;
        QVERIFY(takeover.due(s)); // 解除暂停
        for (auto flag:{&Situation::session,&Situation::present}) { // 切回会话、解锁、插回鼠标
            s.*flag=false;
            QVERIFY(!takeover.due(s));
            s.*flag=true;
            QVERIFY(takeover.due(s));
        }
        s.record.clear(); // 没有授权记录绝不自动启动，免得弹密码框
        QVERIFY(!takeover.due(s));
    }
    void reconnectIsLimitedToTransientFailures()
    {
        for (int status:{4,6,11,13,20,23}) QVERIFY(transient(status,false));
        for (int status:{0,9,30,39,42,43,50,51,52,53,126,127}) QVERIFY(!transient(status,false));
        QVERIFY(transient(9,true));
        std::deque<int64_t> attempts;
        QCOMPARE(reconnectDelay(attempts,1000),1000);
        QCOMPARE(reconnectDelay(attempts,3000),3000);
        QCOMPARE(reconnectDelay(attempts,7000),10000);
        QCOMPARE(reconnectDelay(attempts,20000),-1);
        QCOMPARE(reconnectDelay(attempts,600999),-1);
        QCOMPARE(reconnectDelay(attempts,601000),10000);
    }
    void helperDigestFollowsTheFile()
    {
        QTemporaryDir dir(QDir::currentPath()+u"/grant-XXXXXX"_s);
        QFile file(dir.filePath(u"helper"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("one");
        file.flush();
        const auto first=fileDigest(QFile::encodeName(file.fileName()).constData());
        QCOMPARE(first,std::string("7692c3ad3540bb803c020b3aee66cd8887123234ea0c6e7143c0add73ff431ed"));
        file.write("two");
        file.flush();
        QVERIFY(fileDigest(QFile::encodeName(file.fileName()).constData())!=first);
        QVERIFY(fileDigest(QFile::encodeName(dir.filePath(u"missing"_s)).constData()).empty());
    }
};
QTEST_GUILESS_MAIN(GrantTest)
#include "GrantTest.moc"
