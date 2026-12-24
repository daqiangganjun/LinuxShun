#include "ProfileSafety.h"
#include "BackupIO.h"
#include "ClipStore.h"
#include "clipboard/PrivateFiles.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::profile {
namespace {
bool privateNode(const QString& path, bool dir)
{
    struct stat st {};
    if (::lstat(QFile::encodeName(path), &st) != 0 || st.st_uid != getuid()) return false;
    return dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode) && st.st_nlink == 1;
}
bool checkDatabase(const QString& dbPath, QSet<QString> files)
{
    if (!QFileInfo::exists(dbPath)) return files.isEmpty();
    const QString connection = QUuid::createUuid().toString();
    auto verify = [&]() {
        auto db = QSqlDatabase::addDatabase(u"QSQLITE"_s, connection);
        db.setDatabaseName(dbPath);
        db.setConnectOptions(u"QSQLITE_OPEN_READONLY;QSQLITE_BUSY_TIMEOUT=100"_s);
        if (!db.open()) return false;
        QSqlQuery q(db);
        if (!q.exec(u"PRAGMA quick_check"_s) || !q.next() || q.value(0).toString() != u"ok") return false;
        if (files.isEmpty()) return true;
        if (!q.exec(u"SELECT id,kind,look,project,imageFormat FROM clips"_s)) return false;
        while (q.next()) {
            const auto id = q.value(0).toLongLong();
            if (id <= 0) return false;
            if (q.value(1).toInt() == int(ClipKind::Image) || q.value(2).toInt()) {
                const int format = q.value(4).toInt();
                if (format < 0 || format > 2) return false;
                files.remove(u"images/%1.%2"_s.arg(id).arg(clipImageExtension(ClipImageFormat(format))));
            }
            if (q.value(3).toBool()) files.remove(u"projects/%1.wsedit"_s.arg(id));
        }
        static const QRegularExpression orphan(u"^(images/[1-9][0-9]*\\.(png|gif|jpg)|projects/[1-9][0-9]*\\.wsedit)\\z"_s);
        return !q.lastError().isValid() && std::ranges::all_of(files,[](const QString& file){return orphan.match(file).hasMatch();});
    };
    const bool ok = verify();
    QSqlDatabase::removeDatabase(connection);
    return ok;
}
bool publish(const QString& path, const QString& next)
{
    if (::renameat2(AT_FDCWD, QFile::encodeName(path), AT_FDCWD, QFile::encodeName(next), RENAME_NOREPLACE)) return false;
    const int root = ::open(QFile::encodeName(QFileInfo(next).path()), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (root < 0) return false;
    const bool synced = ::fsync(root) == 0;
    ::close(root);
    return synced;
}
const QString invalid = u"恢复事务不完整或内容已变化，未应用备份。"_s;
const QString marker = u"/.linuxshun-confirmed.json"_s;
const QRegularExpression namePattern(u"^\\.linuxshun-restore-[a-f0-9]{32}\\z"_s);

QByteArray fingerprint(const QString& folder, QStringList* owned = nullptr)
{
    if (!ownedDirectory(folder) || !namePattern.match(QFileInfo(folder).fileName()).hasMatch()) return {};
    QDirIterator it(folder, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QStringList paths;
    while (it.hasNext()) paths << it.next();
    paths.sort();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto& path : paths) {
        const auto info = QFileInfo(path);
        if (!privateNode(path, info.isDir())) return {};
        hash.addData(QByteArray::number(path.size()) + ':' + path.toUtf8() + ':');
        if (info.isDir()) continue;
        QFile file(path);
        if (!backupio::read(file)) return {};
        hash.addData(QByteArray::number(file.size()) + ':');
        if (!hash.addData(&file)) return {};
    }
    if (owned) *owned = paths;
    return hash.result().toHex();
}
void discard(const QString& folder, const QStringList& paths)
{
    for (auto it = paths.crbegin(); it != paths.crend(); ++it) {
        if (privateNode(*it, false)) QFile::remove(*it);
        else if (privateNode(*it, true)) QDir().rmdir(*it);
    }
    if (!QDir().rmdir(folder)) qWarning("Restore staging cleanup incomplete");
}
}

bool ownedDirectory(const QString& path)
{
    return path.startsWith(u'/') && privateNode(path, true) && QFileInfo(path).canonicalFilePath() == path;
}
bool safeFile(const QString& path)
{
    const QFileInfo file(path);
    return !file.isSymLink() && (!file.exists() || privateNode(path, false));
}
bool safeHistory(const QString& folder)
{
    if (!QFileInfo::exists(folder) && !QFileInfo(folder).isSymLink())
        return ownedDirectory(QFileInfo(folder).absolutePath());
    if (!ownedDirectory(folder) || !clipprivate::history(folder,false)) return false;
    for (auto suffix : {u""_s, u"-journal"_s, u"-shm"_s, u"-wal"_s})
        if (!safeFile(folder + u"/clipboard.db"_s + suffix)) return false;
    QSet<QString> attachments;
    for (auto sub : {u"images"_s, u"projects"_s}) {
        const QDir dir(folder + u'/' + sub);
        if (!dir.exists() && !QFileInfo(dir.path()).isSymLink()) continue;
        if (!ownedDirectory(dir.path()) || !QFileInfo(dir.path()).isReadable()) return false;
        for (const auto& entry : dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            if (!privateNode(entry.filePath(), false)) return false;
            attachments.insert(sub + u'/' + entry.fileName());
        }
    }
    return checkDatabase(folder + u"/clipboard.db"_s, attachments);
}

std::shared_ptr<Restore> Restore::create(const QString& root)
{
    if (!ownedDirectory(root)) return {};
    auto txn = std::make_shared<Restore>();
    txn->folder = root + u"/.linuxshun-restore-"_s + QUuid::createUuid().toString(QUuid::Id128);
    return txn;
}
QString Restore::extract(const QString& zip)
{
    const QString problem = backupfiles::unpack(zip, folder);
    if (!problem.isEmpty()) return problem;
    digest = fingerprint(folder);
    return digest.isEmpty() ? invalid : QString();
}
bool Restore::valid() const { return !digest.isEmpty() && digest == fingerprint(folder); }
void Restore::cancel()
{
    QStringList paths;
    if (!digest.isEmpty() && digest == fingerprint(folder, &paths)) discard(folder, paths);
}
QString Restore::confirm(backupfiles::Parts parts)
{
    if (!valid() || !parts || (parts & backupfiles::kEveryPart) != parts) return invalid;
    auto problem = backupfiles::choose(folder, parts);
    if (!problem.isEmpty()) return problem;
    digest = fingerprint(folder);
    if (digest.isEmpty()) return invalid;
    const auto info = QFileInfo(folder);
    const auto state = QJsonDocument(QJsonObject{{u"id"_s, info.fileName()}, {u"confirmed"_s, true},
        {u"selection"_s, int(parts.toInt())}, {u"sha256"_s, QString::fromLatin1(digest)}}).toJson();
    const auto ready = info.path() + marker;
    QFile next(folder + u".ready"_s);
    if (!next.open(QIODevice::NewOnly | QIODevice::WriteOnly) || next.write(state) != state.size()
        || !next.flush() || ::fsync(next.handle()) || !publish(next.fileName(), ready)) return invalid;
    return {};
}
QString consume(const QString& root, const QString& output)
{
    if (!ownedDirectory(root)) return invalid;
    const auto ready = root + marker;
    if (!QFileInfo::exists(ready) && !QFileInfo(ready).isSymLink()) return {};
    QFile receipt(ready);
    if (!safeFile(ready) || !backupio::read(receipt) || receipt.size() > 4096) return invalid;
    const auto state = QJsonDocument::fromJson(receipt.readAll()).object();
    receipt.close();
    const auto id = state.value(u"id"_s).toString();
    if (!namePattern.match(id).hasMatch() || !state.value(u"confirmed"_s).toBool()) return invalid;
    const auto folder = root + u'/' + id;
    // 先领取事务，再触碰用户文件。中断时保留现场，禁止下一次自动重放。
    if (!publish(ready, folder + u".claimed"_s)) return invalid;
    QStringList paths;
    const auto digest = fingerprint(folder, &paths);
    if (digest.isEmpty() || digest != state.value(u"sha256"_s).toString().toLatin1()) return invalid;
    QFile manifest(folder + u"/backup.json"_s);
    if (!backupio::read(manifest) || QJsonDocument::fromJson(manifest.readAll()).object().value(u"restore"_s)
        != state.value(u"selection"_s)) return invalid;
    manifest.close();
    if (!safeFile(output)) return invalid;
    const auto error = backupfiles::apply(folder, output, root);
    if (error.isEmpty()) {
        discard(folder, paths);
        if (!QFile::remove(folder + u".claimed"_s)) qWarning("Cannot remove consumed receipt");
    }
    return error;
}
}
