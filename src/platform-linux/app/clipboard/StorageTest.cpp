#include "ClipStore.h"
#include "ClipBackupFiles.h"
#include "ProfileSafety.h"
#include "Restore.h"
#include "Exports.h"
#include "PrivateFiles.h"
#include <QProcess>
#include "PosixPath.h"
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <sys/stat.h>

using namespace Qt::StringLiterals;
using namespace ws;
namespace {
constexpr qint64 now = 1800000000000;
int mode(const QString& path)
{
    struct stat st{};
    return lstat(QFile::encodeName(path),&st) ? -1 : int(st.st_mode & 0777);
}
bool sql(const QString& folder,const QString& command)
{
    auto name = QUuid::createUuid().toString();
    const bool ok = [&] {
        auto db = QSqlDatabase::addDatabase(u"QSQLITE"_s,name);
        db.setDatabaseName(folder+u"/clipboard.db"_s);
        return db.open() && QSqlQuery(db).exec(command);
    }();
    QSqlDatabase::removeDatabase(name);
    return ok;
}
ClipCapture image()
{
    return {.kind=ClipKind::Image,.imageData="png",.hash="unique-image",.project="project"};
}
}

namespace ws::clipprivate {
void checkpoint(const char* point)
{
    if (qgetenv("CLIP_TEST_STOP")==point) ::_exit(47);
    if (qgetenv("CLIP_TEST_STOP")=="validate" && !strcmp(point,"exchange")) {
        const auto current=qEnvironmentVariable("CLIP_TEST_ROOT")+u"/clipboard"_s;
        if (!sql(current,u"ALTER TABLE clips DROP COLUMN summary"_s)) ::_exit(49);
    }
}
}

class StorageTest final : public QObject {
    Q_OBJECT
    QTemporaryDir root;
    QString path() const { return root.filePath(QString::fromLatin1(QTest::currentTestFunction())); }
    bool pack(const QString& folder, bool damaged = false)
    {
        ClipStore db(folder+u"/source"_s);
        if (!db.open(now) || !db.add(image(),now)) return false;
        db.close();
        if (damaged && !sql(db.folder(),u"ALTER TABLE clips DROP COLUMN summary"_s)) return false;
        return clipbackup::pack(db.folder(),folder+u"/zip"_s,u"test"_s,QDateTime::currentDateTime()).problem.isEmpty();
    }
private slots:
    void interruption_data()
    {
        QTest::addColumn<QString>("point");
        for (auto stage : {"insert","attachment","delete","deleted","exchange","validate"})
            QTest::newRow(stage)<<QString::fromLatin1(stage);
    }
    void interruption()
    {
        QFETCH(QString,point);
        const auto base=path()+point;
        const auto folder=base+u"/clipboard"_s;
        ClipStore db(folder);
        QVERIFY(db.open(now));
        const bool restore=point==u"exchange" || point==u"validate";
        const auto old=db.add(point.startsWith(u"delete") ? image() : ClipCapture{.text=u"old"_s},now);
        db.close();
        if (restore) {
            QVERIFY(pack(base));
            QVERIFY(cliprestore::prepare(base+u"/zip"_s,base).problem.isEmpty());
        }
        QProcess child;
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert(u"CLIP_TEST_STOP"_s,point);
        env.insert(u"CLIP_TEST_ROOT"_s,base);
        child.setProcessEnvironment(env);
        child.start(QCoreApplication::applicationFilePath(),{u"childCrash"_s});
        QVERIFY(child.waitForFinished(5000));
        QCOMPARE(child.exitCode(),47);
        if (point==u"exchange") cliprestore::apply(base);
        QVERIFY(profile::safeHistory(folder));
        QVERIFY(db.open(now));
        db.flush();
        if (point==u"deleted") {
            QVERIFY(db.clips().empty());
            QVERIFY(!QFileInfo::exists(folder+u"/images/1.png"_s));
        } else {
            QCOMPARE(db.clips().size(),1u);
            QVERIFY(db.clip(old));
            if (point==u"delete" || point==u"exchange") QVERIFY(QFileInfo::exists(db.imagePath(old)));
            else QCOMPARE(db.clip(old)->text,u"old"_s);
        }
        if (point==u"attachment") QVERIFY(!QFileInfo::exists(folder+u"/images/2.png"_s));
    }
    void childCrash()
    {
        const auto point=qgetenv("CLIP_TEST_STOP");
        if (point.isEmpty()) return;
        const auto base=qEnvironmentVariable("CLIP_TEST_ROOT");
        if (point=="validate" || point=="exchange") {
            auto result=cliprestore::apply(base);
            if (point=="validate" && result.what==clipbackup::Start::Failed) ::_exit(47);
            QFAIL("Restore interruption missed");
        }
        ClipStore db(base+u"/clipboard"_s);
        db.setLimits({1,0},now);
        QVERIFY(db.open(now));
        if (point.startsWith("delete")) db.clearHistory();
        else db.add(point=="insert" ? ClipCapture{.text=u"new"_s} : image(),now+1);
        db.flush();
        QFAIL("Write interruption missed");
    }
    void exportLifetime()
    {
        const auto folder=path()+u"/dragged"_s;
        QStringList files;
        {
            clipfiles::Plan plan;
            plan.files.push_back({u"example"_s,u".txt"_s,"temporary",{}});
            exports::Batch batch(folder,std::move(plan));
            QVERIFY(batch.prepare(files));
            QCOMPARE(mode(batch.folder),0700);
            QCOMPARE(mode(files.front()),0600);
        }
        QVERIFY(!QFileInfo::exists(files.front()));
        const auto outside=root.filePath(u"outside"_s);
        QVERIFY(QDir().mkpath(outside));
        QFile keep(outside+u"/keep"_s);
        QVERIFY(keep.open(QIODevice::WriteOnly));
        keep.close();
        auto link=folder+u"/drag 1"_s;
        QVERIFY(QFile::link(outside,link));
        exports::recover(folder);
        QVERIFY(keep.exists());
        QVERIFY(QFile::remove(link));
    }
    void permissions()
    {
        const auto folder=path()+u"/clipboard"_s;
        ClipStore db(folder);
        QVERIFY(db.open(now));
        const auto id=db.add(image(),now);
        db.flush();
        for (auto name : {folder,folder+u"/images"_s,folder+u"/projects"_s}) QCOMPARE(mode(name),0700);
        for (auto name : {folder+u"/clipboard.db"_s,folder+u"/clipboard.db-wal"_s,folder+u"/clipboard.db-shm"_s,db.imagePath(id),db.projectPath(id)})
            QCOMPARE(mode(name),0600);
        db.close();
        ::chmod(QFile::encodeName(folder),0777);
        ::chmod(QFile::encodeName(folder+u"/clipboard.db"_s),0666);
        QVERIFY(profile::safeHistory(folder));
        QCOMPARE(mode(folder),0700);
        QCOMPARE(mode(folder+u"/clipboard.db"_s),0600);
        QVERIFY(pack(path()));
        QCOMPARE(mode(path()+u"/zip"_s),0600);
        QVERIFY(cliprestore::prepare(path()+u"/zip"_s,path()).problem.isEmpty());
        QCOMPARE(cliprestore::apply(path()).what,clipbackup::Start::Restored);
        QCOMPARE(mode(folder),0700);
        QCOMPARE(mode(folder+u"/clipboard.db"_s),0600);
    }
    void orphan()
    {
        ClipStore db(path());
        QVERIFY(db.open(now));
        qint64 id=db.add(image(),now);
        db.flush();
        const auto file=db.imagePath(id);
        db.remove(std::span(&id,1));
        db.close();
        QVERIFY(QFileInfo::exists(file));
        QVERIFY(profile::safeHistory(path()));
        QVERIFY(db.open(now));
        db.flush();
        QVERIFY(!QFileInfo::exists(file));
    }
    void damagedCurrent()
    {
        QVERIFY(pack(path()));
        QVERIFY(QDir(path()).mkdir(u"clipboard"_s));
        QFile broken(path()+u"/clipboard/clipboard.db"_s);
        QVERIFY(broken.open(QFile::WriteOnly));
        broken.write("not a database");
        broken.close();
        QVERIFY(cliprestore::prepare(path()+u"/zip"_s,path()).problem.isEmpty());
        QCOMPARE(cliprestore::apply(path()).what,clipbackup::Start::Restored);
        ClipStore db(path()+u"/clipboard"_s);
        QVERIFY(db.open(now));
        QCOMPARE(db.clips().size(),1u);
    }
    void missingSummary()
    {
        QVERIFY(pack(path(),true));
        QVERIFY(!cliprestore::prepare(path()+u"/zip"_s,path()).problem.isEmpty());
    }
    void failedInsert()
    {
        ClipStore db(path());
        db.setLimits({1,0},now);
        QVERIFY(db.open(now));
        auto old=db.add(image(),now);
        db.flush();
        bool lost=false;
        db.setListener({.lost=[&]{lost=true;}});
        QVERIFY(sql(path(),u"CREATE TRIGGER full BEFORE INSERT ON clips BEGIN SELECT RAISE(ROLLBACK,'disk full'); END"_s));
        auto attempted=db.add({.text=u"uncommitted"_s},now+1);
        db.flush();
        QVERIFY(!db.clip(attempted) && db.clip(old) && lost);
        db.close();
        QVERIFY(db.open(now));
        QVERIFY(db.clip(old) && QFileInfo::exists(db.imagePath(old)));
    }
    void failedInsertPastCutoff()
    {
        ClipStore db(path());
        db.setLimits({0,1},now);
        QVERIFY(db.open(now));
        auto old=db.add(image(),now);
        db.flush();
        QVERIFY(sql(path(),u"CREATE TRIGGER full BEFORE INSERT ON clips BEGIN SELECT RAISE(ROLLBACK,'disk full'); END"_s));
        db.add({.text=u"uncommitted"_s},now+86400001);
        db.flush();
        QVERIFY(db.clip(old) && QFileInfo::exists(db.imagePath(old)));
    }
    void failedDelete()
    {
        ClipStore db(path());
        QVERIFY(db.open(now));
        auto old=db.add(image(),now);
        db.flush();
        auto file=db.imagePath(old);
        bool lost=false;
        db.setListener({.lost=[&]{lost=true;}});
        QVERIFY(sql(path(),u"CREATE TRIGGER blocked BEFORE DELETE ON clips BEGIN SELECT RAISE(ROLLBACK,'disk full'); END"_s));
        db.clearHistory();
        db.flush();
        QVERIFY(QFileInfo::exists(file) && db.clip(old) && lost);
        QVERIFY(db.remove(std::span(&old,1)).empty());
        db.close();
        QVERIFY(db.open(now));
        QVERIFY(db.clip(old) && QFileInfo::exists(file));
    }
    void longFiles()
    {
        ClipStore db(path());
        QVERIFY(db.open(now));
        QStringList paths;
        for (int i=0;i<1200;++i) paths << u"/home/example/path of sufficient length/0000000000000000000000000/%1"_s.arg(i);
        const auto id=db.add({.kind=ClipKind::Files,.text=posix::fileList(paths)},now);
        QCOMPARE(db.clip(id)->files(),paths);
        db.close();
        QVERIFY(db.open(now));
        QCOMPARE(db.clip(id)->files(),paths);
    }
};
QTEST_GUILESS_MAIN(StorageTest)
#include "StorageTest.moc"
