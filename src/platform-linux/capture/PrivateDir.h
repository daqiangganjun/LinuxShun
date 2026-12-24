#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <functional>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace ws::capture {
// 锚定到目录描述符。文件标记绑定目录和 inode，目录改名或替换时不靠路径清理。
class PrivateDir {
    int fd = -1;
    bool created = false;
    QByteArray identity;
    static constexpr auto tag = "user.linuxshun.capture";
    static QByteArray leaf(const QString& name)
    {
        return name.contains(u'/') || name.contains(QChar::Null) || name == u"." || name == u".."
            ? QByteArray() : QFile::encodeName(name);
    }
    QByteArray stamp(const struct stat& info) const
    {
        return identity + '-' + QByteArray::number(qulonglong(info.st_ino));
    }
    bool owned(int file, struct stat& info) const
    {
        char data[128];
        const auto n = fgetxattr(file, tag, data, sizeof data);
        return n > 0 && !fstat(file, &info) && S_ISREG(info.st_mode) && info.st_uid == geteuid()
            && info.st_nlink == 1 && QByteArrayView(data,n) == stamp(info);
    }
public:
    explicit PrivateDir(const QString& folder, bool create = false)
    {
        if (!QDir::isAbsolutePath(folder) || folder.contains(QChar::Null))
            return;
        const auto parts = QDir::cleanPath(folder).split(u'/', Qt::SkipEmptyParts);
        if (parts.isEmpty())
            return;
        constexpr int flags = O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW | O_RDONLY;
        int parent = ::open("/", flags);
        for (int i = 0; parent >= 0 && i < parts.size(); ++i) {
            auto name = leaf(parts.at(i));
            if (create && i == parts.size() - 1)
                created = ::mkdirat(parent, name.constData(), 0700) == 0;
            int child = ::openat(parent, name.constData(), flags);
            ::close(parent);
            parent = child;
        }
        if (parent < 0)
            return;
        struct stat info{};
        if (::fstat(parent, &info) || info.st_uid != geteuid() || (info.st_mode & (S_IWOTH | S_IWGRP))) {
            ::close(parent);
            return;
        }
        fd = parent;
        identity = QByteArray::number(qulonglong(info.st_dev)) + '-' + QByteArray::number(qulonglong(info.st_ino));
    }
    ~PrivateDir() { if (fd >= 0) ::close(fd); }
    PrivateDir(const PrivateDir&) = delete;
    bool valid() const { return fd >= 0; }
    bool claim(const QByteArray& role) const
    {
        if (!valid()) return false;
        const auto expected = role + '-' + identity;
        char mark[160];
        const auto size = fgetxattr(fd, tag, mark, sizeof mark);
        if (size >= 0)
            return QByteArrayView(mark, size) == expected;
        if (!created || errno != ENODATA || !QDir(anchored()).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            return false;
        return !fsetxattr(fd, tag, expected.constData(), expected.size(), XATTR_CREATE);
    }
    bool marked(const QString& name) const
    {
        const int file = openat(fd, leaf(name).constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (file < 0) return false;
        struct stat info{};
        const bool ok = owned(file, info);
        ::close(file);
        return ok;
    }
    QString anchored() const { return QStringLiteral("/proc/self/fd/%1").arg(fd); }
    bool plain(const QString& name) const
    {
        struct stat info{};
        return !fstatat(fd, leaf(name).constData(), &info, AT_SYMLINK_NOFOLLOW)
            && S_ISREG(info.st_mode) && info.st_uid == geteuid() && info.st_nlink == 1;
    }
    bool remove(const QString& name, qint64 before = LLONG_MAX) const
    {
        const auto bytes = leaf(name);
        int file = openat(fd, bytes.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (file < 0)
            return false;
        struct stat info{}, now{};
        const bool ok = owned(file, info) && info.st_mtim.tv_sec * 1000LL + info.st_mtim.tv_nsec / 1000000 < before
            && !fstatat(fd, bytes.constData(), &now, AT_SYMLINK_NOFOLLOW)
            && now.st_dev == info.st_dev && now.st_ino == info.st_ino && !unlinkat(fd, bytes.constData(), 0);
        ::close(file);
        return ok;
    }
    bool write(const QString& name, const std::function<bool(QFile&)>& save, bool replace = false) const
    {
        const auto bytes = leaf(name);
        if (!valid() || bytes.isEmpty())
            return false;
        auto temp = ".capture-" + QUuid::createUuid().toByteArray(QUuid::Id128);
        const int handle = openat(fd, temp.constData(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_EXCL, 0600);
        if (handle < 0)
            return false;
        QFile out;
        struct stat info{};
        bool ok = out.open(handle, QIODevice::WriteOnly, QFile::AutoCloseHandle);
        if (!ok)
            ::close(handle);
        if (ok) {
            auto marker = stampOf(handle);
            ok = !marker.isEmpty() && !fsetxattr(handle, tag, marker.data(), marker.size(), XATTR_CREATE)
                && save(out) && out.flush() && !fsync(handle);
        }
        if (ok && replace && !fstatat(fd, bytes.constData(), &info, AT_SYMLINK_NOFOLLOW))
            ok = marked(name);
        if (ok && !renameat2(fd, temp.constData(), fd, bytes.constData(), replace ? 0 : RENAME_NOREPLACE)) {
            fsync(fd);
            return true;
        }
        unlinkat(fd, temp.constData(), 0);
        return false;
    }
    QByteArray stampOf(int file) const
    {
        struct stat info{};
        return fstat(file, &info) ? QByteArray{} : stamp(info);
    }
};
}
