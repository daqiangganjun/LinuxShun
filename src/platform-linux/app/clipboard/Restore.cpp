#include "Restore.h"
#include "ProfileSafety.h"
#include "PrivateFiles.h"
#include "ClipStore.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QTemporaryDir>
#include <QUuid>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::cliprestore {
namespace {
const auto ready = u"/.clipboard-ready"_s;
clipbackup::Started result;
QString previous;
ino_t replaced = 0;
ino_t identity(const QString& folder)
{
    struct stat st{};
    return !::lstat(QFile::encodeName(folder),&st) && S_ISDIR(st.st_mode) && st.st_uid==getuid() ? st.st_ino : 0;
}
QString error()
{
    return QCoreApplication::translate("ws::App","历史数据库、附件或目录校验不通过，未覆盖现有历史。请检查备份和数据目录权限。");
}

bool complete(const QString& folder,bool beforeMigration=false)
{
    const auto name = QUuid::createUuid().toString();
    const bool ok = [&] {
        auto db = QSqlDatabase::addDatabase(u"QSQLITE"_s,name);
        db.setDatabaseName(folder + u"/clipboard.db"_s);
        db.setConnectOptions(u"QSQLITE_OPEN_READONLY"_s);
        if (!db.open()) return false;
        QSqlQuery q(db);
        if (!q.exec(u"SELECT count(*) FROM sqlite_master WHERE type IN ('trigger','view')"_s) || !q.next() || q.value(0).toInt()) return false;
        if (beforeMigration) return q.exec(u"SELECT id,kind,text,hash,created,used FROM clips LIMIT 0"_s);
        if (!q.exec(u"SELECT id,kind,look,project,imageFormat,text,hash,created,used FROM clips"_s)) return false;
        while (q.next()) {
            const auto id = q.value(0).toLongLong();
            const auto format = q.value(4).toInt();
            if (id <= 0 || format < 0 || format > 2) return false;
            if (q.value(1).toInt() == int(ClipKind::Image) || q.value(2).toInt()) {
                auto image = folder + u"/images/%1.%2"_s.arg(id).arg(clipImageExtension(ClipImageFormat(format)));
                if (!QFileInfo(image).isFile() || !QFileInfo(image).size()) return false;
            }
            if (q.value(3).toBool() && !QFileInfo(folder + u"/projects/%1.wsedit"_s.arg(id)).isFile()) return false;
        }
        return !q.lastError().isValid();
    }();
    QSqlDatabase::removeDatabase(name);
    return ok;
}

bool loadable(const QString& folder)
{
    if (!profile::safeHistory(folder) || !complete(folder,true)) return false;
    ClipStore probe(folder);
    probe.setLimits({0,0},0);
    if (!probe.open(0)) return false;
    probe.close();
    // 关闭 WAL，避免只读的复核在候选目录新建 shm。
    const auto name=QUuid::createUuid().toString();
    bool ok=false;
    {
        auto db=QSqlDatabase::addDatabase(u"QSQLITE"_s,name);
        db.setDatabaseName(folder+u"/clipboard.db"_s);
        if (db.open()) {
            QSqlQuery q(db);
            ok=q.exec(u"PRAGMA journal_mode=DELETE"_s) && q.next() && q.value(0).toString()==u"delete";
        }
    }
    QSqlDatabase::removeDatabase(name);
    return ok && complete(folder);
}

QByteArray verify(const QString& dir)
{
    if (!profile::safeHistory(dir) || !complete(dir)) return {};
    struct stat st{};
    if (::lstat(QFile::encodeName(dir),&st)) return {};
    QCryptographicHash digest(QCryptographicHash::Sha256);
    digest.addData(QByteArray::number(qulonglong(st.st_ino)));
    for (const QString& suffix : {QString(),u"/images"_s,u"/projects"_s}) {
        const auto folder = dir + suffix;
        if (!profile::ownedDirectory(folder)) return {};
        const auto entries = QDir(folder).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,QDir::Name);
        for (const auto& entry : entries) {
            const auto name = entry.fileName();
            if (suffix.isEmpty() && (name == u"images" || name == u"projects")) continue;
            if (!entry.isFile() || !profile::safeFile(entry.filePath()) || (!suffix.size() && name != u"clipboard.db")) return {};
            QFile file(entry.filePath());
            if (!file.open(QIODevice::ReadOnly)) return {};
            digest.addData((suffix + u'/' + name + u'/' + QString::number(entry.size()) + u'/').toUtf8());
            if (!digest.addData(&file) || ::fsync(file.handle())) return {};
        }
    }
    return digest.result().toHex();
}
}

clipbackup::Summary prepare(const QString& zip, const QString& root)
{
    if (!profile::ownedDirectory(root) || !QFileInfo(zip).isFile()) return {error()};
    QTemporaryDir transaction(root + u"/.clip-stage-XXXXXX"_s);
    if (!transaction.isValid()) return {error()};
    const auto history = transaction.filePath(u"history"_s);
    auto summary = clipbackup::unpack(zip,history);
    if (!summary.problem.isEmpty()) return summary;
    if (!loadable(history)) return {error()};
    const auto stamp = verify(history);
    QFile marker(transaction.filePath(u"confirmed"_s));
    if (stamp.isEmpty() || !marker.open(QIODevice::WriteOnly | QIODevice::NewOnly)
        || !marker.setPermissions(QFile::ReadOwner|QFile::WriteOwner) || marker.write(stamp) != stamp.size() || !marker.flush() || ::fsync(marker.handle())) return {error()};
    if (::renameat2(AT_FDCWD,QFile::encodeName(transaction.path()),AT_FDCWD,QFile::encodeName(root+ready),RENAME_NOREPLACE))
        return {error()};
    transaction.setAutoRemove(false);
    return summary;
}
clipbackup::Started apply(const QString& root)
{
    opened();
    const auto staged = root + ready;
    if (!QFileInfo::exists(staged) && !QFileInfo(staged).isSymLink()) return result = {};
    const auto history = staged + u"/history"_s;
    const auto current = clipbackup::historyFolder(root);
    QFile marker(staged + u"/confirmed"_s);
    const bool had = QFileInfo::exists(current);
    const bool safe = profile::ownedDirectory(root) && profile::ownedDirectory(staged)
        && profile::safeFile(marker.fileName()) && marker.open(QIODevice::ReadOnly) && marker.size()==64
        && (!had ? profile::safeHistory(current) : profile::ownedDirectory(current) && clipprivate::history(current,false));
    const auto expected = safe ? marker.readAll() : QByteArray();
    const bool valid = safe && expected.size()==64 && verify(history)==expected;
    // 交换后的中断可由目录 inode 与摘要辨认，避免再次交换。
    const bool resumed = !valid && safe && expected.size()==64 && had && verify(current)==expected;
    bool switched = resumed || (valid && !::renameat2(AT_FDCWD,QFile::encodeName(history),AT_FDCWD,QFile::encodeName(current),
        had ? RENAME_EXCHANGE : RENAME_NOREPLACE));
    if (switched) {
        clipprivate::checkpoint("exchange");
        if (!loadable(current)) {
            if (::renameat2(AT_FDCWD,QFile::encodeName(current),AT_FDCWD,QFile::encodeName(history),
                had ? RENAME_EXCHANGE : RENAME_NOREPLACE)) qWarning("Clipboard restore rollback failed");
            switched=false;
        }
    }
    const auto archive = root + (switched ? u"/clipboard.previous-"_s : u"/clipboard.rejected-"_s) + QUuid::createUuid().toString(QUuid::Id128);
    if (profile::ownedDirectory(staged) && ::renameat2(AT_FDCWD,QFile::encodeName(staged),AT_FDCWD,QFile::encodeName(archive),RENAME_NOREPLACE))
        qWarning("Clipboard recovery folder preserved in staging");
    if (!switched) {
        qWarning("Clipboard restore rejected or atomic exchange unavailable");
        return result = {clipbackup::Start::Failed,error()};
    }
    if (had) {
        previous=(profile::ownedDirectory(archive) ? archive : staged)+u"/history"_s;
        replaced=identity(current);
    }
    return result = {clipbackup::Start::Restored,{}};
}
void opened() { previous.clear(); replaced=0; }
bool rollback(const QString& root)
{
    const auto current=clipbackup::historyFolder(root);
    if (previous.isEmpty() || !replaced || identity(current)!=replaced || !profile::ownedDirectory(previous)) return false;
    result={clipbackup::Start::Failed,error()};
    const auto before=std::exchange(previous,{});
    if (::renameat2(AT_FDCWD,QFile::encodeName(current),AT_FDCWD,QFile::encodeName(before),RENAME_EXCHANGE)) {
        qWarning("Clipboard restore rollback failed during startup");
        return false;
    }
    return true;
}
clipbackup::Started started() { return result; }
}
