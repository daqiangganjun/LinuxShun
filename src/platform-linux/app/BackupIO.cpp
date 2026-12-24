#include "BackupIO.h"
#include "BackupFiles.h"
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUuid>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::backupio {
namespace {
struct Directory {
    explicit Directory(const QString& path)
    {
        if (!path.startsWith(u'/') || path.contains(QChar::Null) || QDir::cleanPath(path) != path) return;
        fd = ::open("/", O_DIRECTORY | O_RDONLY | O_CLOEXEC);
        for (const auto& part : path.split(u'/', Qt::SkipEmptyParts)) {
            if (fd < 0) return;
            int next = ::openat(fd, QFile::encodeName(part), O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY);
            ::close(fd);
            fd = next;
        }
    }
    Directory(const Directory&) = delete;
    ~Directory() { if (fd >= 0) ::close(fd); }
    int fd = -1;
};
bool regular(int dir, const QByteArray& leaf, bool allowNew)
{
    struct stat st {};
    if (::fstatat(dir, leaf, &st, AT_SYMLINK_NOFOLLOW) < 0) return allowNew && errno == ENOENT;
    return S_ISREG(st.st_mode) && st.st_nlink == 1;
}
}
bool contained(const QString& path, const QString& folder)
{
    if (folder == u"/" || !folder.startsWith(u'/') || !path.startsWith(folder + u'/')
        || path.contains(QChar::Null) || QDir::cleanPath(path) != path) return false;
    const QFileInfo file(path);
    Directory dir(file.path());
    return dir.fd >= 0 && regular(dir.fd, QFile::encodeName(file.fileName()), true);
}
bool read(QFile& file)
{
    const QFileInfo info(file);
    if (info.filePath().contains(QChar::Null)) return false;
    Directory dir(info.absolutePath());
    if (dir.fd < 0) return false;
    int fd = ::openat(dir.fd, QFile::encodeName(info.fileName()), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1
        && file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) return true;
    ::close(fd);
    return false;
}
QString save(const QString& target, const QByteArray& data, bool replace)
{
    const QFileInfo info(target);
    Directory dir(info.absolutePath());
    const auto leaf = QFile::encodeName(info.fileName());
    const auto error = u"无法安全写入备份，请检查路径、链接、权限和可用空间。"_s;
    if (dir.fd < 0 || target.contains(QChar::Null) || !regular(dir.fd, leaf, true)) return error;
    QTemporaryDir session;
    if (!session.isValid()) return error;
    const auto staged = session.filePath(u"verify.zip"_s);
    QFile test(staged);
    if (!test.open(QIODevice::NewOnly | QIODevice::WriteOnly) || test.write(data) != data.size() || !test.flush()) return error;
    test.close();
    const auto problem = backupfiles::unpack(staged, session.filePath(u"readback"_s));
    if (!problem.isEmpty()) return u"备份校验失败，请检查文件名冲突或无效的插件文件名。"_s + problem;

    const auto part = QUuid::createUuid().toByteArray(QUuid::Id128) + ".part";
    const int fd = ::openat(dir.fd, part, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return error;
    QFile output;
    const bool ok = output.open(fd, QIODevice::ReadWrite) && output.write(data) == data.size()
        && output.flush() && ::fsync(fd) == 0 && output.seek(0) && output.readAll() == data && output.error() == QFile::NoError;
    output.close();
    ::close(fd);
    if (!ok || ::renameat2(dir.fd, part, dir.fd, leaf, replace ? 0 : RENAME_NOREPLACE) != 0) {
        ::unlinkat(dir.fd, part, 0);
        return error;
    }
    return ::fsync(dir.fd) == 0 ? QString() : error;
}
}
