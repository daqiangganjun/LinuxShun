#pragma once
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QScopeGuard>
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace ws::models {
using namespace Qt::StringLiterals;
inline constexpr auto runtimeHash = "245a6f8c38127551057a1cd1ffd59f0a186a227ade4f3492dea2494eb565542e";
inline constexpr auto runtimeName = u"libonnxruntime.so.1.30.0";
inline constexpr qint64 runtimeSize = 28985152;

inline bool trusted(const struct stat& info)
{
    return (info.st_uid == geteuid() || !info.st_uid) && !(info.st_mode & 0022);
}

inline bool trustedDirectory(const QString& folder)
{
    struct stat info{};
    return QDir::isAbsolutePath(folder) && QFileInfo(folder).canonicalFilePath() == QDir::cleanPath(folder)
        && !lstat(QFile::encodeName(folder).constData(), &info) && S_ISDIR(info.st_mode) && trusted(info);
}

inline QByteArray identity(const struct stat& info)
{
    QByteArray bytes;
    for (auto n : {quint64(info.st_dev), quint64(info.st_ino), quint64(info.st_size),
             quint64(info.st_ctim.tv_sec), quint64(info.st_ctim.tv_nsec), quint64(info.st_mode)})
        bytes += QByteArray::number(n) + '/';
    return bytes;
}

inline QByteArray identity(const QString& path)
{
    struct stat info{};
    return lstat(QFile::encodeName(path).constData(), &info) ? QByteArray("-") : identity(info);
}

inline bool verified(const QString& name, qint64 size, const QByteArray& digest, int copy = -1)
{
    if (!trustedDirectory(QFileInfo(name).absolutePath()))
        return false;
    const open_how how{.flags = O_RDONLY | O_NONBLOCK | O_CLOEXEC, .resolve = RESOLVE_NO_SYMLINKS};
    const int fd = int(syscall(SYS_openat2, AT_FDCWD, QFile::encodeName(name).constData(), &how, sizeof how));
    if (fd < 0)
        return false;
    const auto close = qScopeGuard([&] { ::close(fd); });
    struct stat info{};
    if (fstat(fd, &info) || !trusted(info) || !S_ISREG(info.st_mode) || info.st_size != size)
        return false;
    static QMutex lock;
    static QHash<QString, QByteArray> checked;
    const auto key = identity(info) + digest;
    {
        QMutexLocker guard(&lock);
        if (copy < 0 && checked.value(name) == key)
            return true;
    }
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (qint64 offset = 0; offset < size;) {
        const auto n = ::read(fd, buffer.data(), std::min(size - offset, qint64(buffer.size())));
        if (n <= 0 || (copy >= 0 && ::write(copy, buffer.constData(), n) != n))
            return false;
        hash.addData(QByteArrayView(buffer.constData(), n));
        offset += n;
    }
    if (hash.result().toHex() != digest || fstat(fd, &info) || identity(info) + digest != key)
        return false;
    QMutexLocker guard(&lock);
    checked.insert(name, key);
    return true;
}

// 装载的是刚验过的同一批字节，目录替换和原文件后续写入不能改变映射。
inline int sealedRuntime(const QString& folder)
{
    int fd = memfd_create("linuxshun-onnxruntime", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0)
        return -1;
    if (!verified(QDir(folder).filePath(QString(runtimeName)), runtimeSize, runtimeHash, fd)
        || fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL)) {
        ::close(fd);
        return -1;
    }
    return fd;
}
}
