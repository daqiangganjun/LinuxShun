#include "RemoteCopy.h"
#include "RemoteFs.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QTemporaryFile>
#include <QTimeZone>

namespace ws::net {
using namespace Qt::StringLiterals;

namespace {
QMutex mutex;
QString copies;

// 只删自己这种结构的内容：<目录>/<16 位十六进制>/<一个文件>，不跟随链接，不递归。
void clear(const QString& folder)
{
    const auto entries = QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    for (const auto& dir : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        const auto name = dir.fileName();
        if (name.size() != 16 || std::ranges::any_of(name, [](QChar c) { return !u"0123456789abcdef"_s.contains(c); })) continue;
        for (const auto& file : QDir(dir.filePath()).entryInfoList(entries)) QFile::remove(file.filePath());
        QDir(folder).rmdir(name);
    }
}
}

void setCopyFolder(const QString& folder)
{
    {
        QMutexLocker lock(&mutex);
        copies = folder;
    }
    if (!QFileInfo(folder).isSymLink()) clear(folder);
}

Copy fetch(const QString& remote, qint64 most, const std::function<bool()>& cancelled)
{
    Copy copy;
    Item item;
    const auto path = remote.toStdWString();
    if ((copy.error = stat(path, item, cancelled))) return copy;
    copy.folder = item.attributes & FILE_ATTRIBUTE_DIRECTORY;
    if (copy.folder) return copy;
    if (most > 0 && item.size > std::uint64_t(most)) { copy.tooLarge = true; return copy; }

    QString root;
    {
        QMutexLocker lock(&mutex);
        root = copies;
    }
    // 同一个文件的同一版本只下载一次。
    const auto id = QString::fromLatin1(QCryptographicHash::hash(
        (remote + u'\n' + QString::number(item.size) + u'\n' + QString::number(item.written)).toUtf8(), QCryptographicHash::Sha256).toHex().first(16));
    const QDir folder(root + u'/' + id);
    if (root.isEmpty() || !QDir().mkpath(folder.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
        copy.error = ERROR_ACCESS_DENIED;
        return copy;
    }
    const auto target = folder.filePath(remote.section(u'\\', -1));
    if (QFileInfo(target).isFile() && QFileInfo(target).size() == qint64(item.size)) { copy.path = target; return copy; }
    QTemporaryFile out(folder.filePath(u".part-XXXXXX"_s));
    if (!out.open()) { copy.error = ERROR_ACCESS_DENIED; return copy; }
    bool whole = true;
    qint64 total = 0;
    copy.error = read(path, [&](const Item&) { return whole = !cancelled || !cancelled(); }, [&](std::string_view part) {
        total += qint64(part.size());
        if (most > 0 && total > most) copy.tooLarge = true;
        return whole = !copy.tooLarge && (!cancelled || !cancelled()) && out.write(part.data(), qint64(part.size())) == qint64(part.size());
    });
    if (copy.error || !whole) return copy;
    if (item.written) out.setFileTime(QDateTime::fromSecsSinceEpoch(item.written / 10000000 - 11644473600LL), QFileDevice::FileModificationTime);
    out.setPermissions(QFile::ReadOwner);
    QFile::remove(target);
    if (!out.rename(target)) { copy.error = ERROR_ACCESS_DENIED; return copy; }
    out.setAutoRemove(false);
    copy.path = target;
    return copy;
}
}
