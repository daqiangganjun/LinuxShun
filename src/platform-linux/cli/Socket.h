#pragma once
#include <windows.h>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QDir>
#include <QScopeGuard>
#include <poll.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <fcntl.h>
#include <climits>

namespace ws::pipe {
inline int socketFd(HANDLE h) { return int(intptr_t(h)-1); }
inline bool peer(int fd, ucred& owner)
{
    socklen_t size = sizeof(owner);
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&owner,&size) && size == sizeof(owner)
        && owner.pid > 0 && owner.uid == geteuid() && getuid() == geteuid();
}
inline QString sibling(QStringView name)
{
    return QFileInfo(QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget()).dir().filePath(name.toString());
}
inline bool sameImage(pid_t pid, const QString& expected)
{
    struct stat a{},b{};
    return !stat(QFile::encodeName(QStringLiteral("/proc/%1/exe").arg(pid)).constData(),&a)
        && !stat(QFile::encodeName(expected).constData(),&b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
inline QByteArray endpoint(std::wstring_view name)
{
    QByteArray dir = qgetenv("XDG_RUNTIME_DIR");
    struct stat st{};
    if (name.empty() || !dir.startsWith('/') || lstat(dir.constData(),&st) || !S_ISDIR(st.st_mode)
        || st.st_uid != geteuid() || (st.st_mode & 077) || getuid() != geteuid()) return {};
    const auto key = QString::fromWCharArray(name.data(),name.size()).toUtf8();
    auto path = dir + "/ls-" + QCryptographicHash::hash(key,QCryptographicHash::Sha256).toHex().left(16);
    if (size_t(path.size()) >= sizeof(sockaddr_un::sun_path)) return {};
    return path;
}
inline sockaddr_un address(const QByteArray& path)
{
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path,path.constData(),path.size()+1);
    return addr;
}
}
