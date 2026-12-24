#include "LinuxIndex.h"
#include <QDir>
#include <QStorageInfo>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

namespace ws::posix {
using namespace Qt::StringLiterals;
int storage(const QString& folder)
{
    if (!QDir::isAbsolutePath(folder) || folder == u"/" || folder.contains(QChar::Null))
        return -1;
    posix::Fd dir(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    for (const auto& segment : folder.split(u'/', Qt::SkipEmptyParts)) {
        if (segment == u".." || segment == u".") return -1;
        const auto name = segment.toUtf8();
        if (mkdirat(dir.fd, name, 0700) && errno != EEXIST) return -1;
        const int fd = openat(dir.fd, name, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return -1;
        ::close(dir.fd);
        dir.fd = fd;
    }
    struct stat st {};
    if (fstat(dir.fd, &st) || st.st_uid != geteuid() || (st.st_mode & 0022) || flock(dir.fd, LOCK_EX | LOCK_NB))
        return -1;
    const auto snapshot = indexfolder::snapshotPath(folder);
    if (!posix::safeTarget(snapshot) || (QFileInfo::exists(snapshot) && !posix::owned(snapshot))) {
        errno = EEXIST;
        return -1;
    }
    if (mkdirat(dir.fd, "content", 0700) && errno != EEXIST)
        return -1;
    if (fstatat(dir.fd, "content", &st, AT_SYMLINK_NOFOLLOW) || !S_ISDIR(st.st_mode) ||
        st.st_uid != geteuid() || (st.st_mode & 0022))
        return -1;
    QTemporaryFile test(QDir(folder).filePath(u".linuxshun-XXXXXX"_s));
    if (!test.open() || !claim(test.handle())) return -1;
    return std::exchange(dir.fd, -1);
}
}

std::optional<bool> ws::indexfolder::onSpinningDisk(const QString& folder)
{
    struct stat st {};
    if (stat(posix::native(folder), &st)) return {};
    QDir device(QStringLiteral("/sys/dev/block/%1:%2").arg(major(st.st_dev)).arg(minor(st.st_dev)));
    device = QDir(device.canonicalPath());
    if (device.exists(QStringLiteral("partition"))) device.cdUp();
    QFile rotational(device.filePath(QStringLiteral("queue/rotational")));
    if (!rotational.open(QIODevice::ReadOnly)) return {};
    return rotational.readLine().trimmed() == "1";
}
