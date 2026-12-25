#pragma once
// 让上游的探测代码（WebDav.cpp、ShareLister.cpp）原样编译，只换掉 Winsock 调用。
#include "../data-plugins/winsock2.h"
#include <QString>
#include <sys/select.h>
#include <optional>

using ADDRINFOW = addrinfo;
struct WSADATA {};
constexpr int MAKEWORD(int low, int high) { return low | high << 8; }
inline int WSAStartup(int, WSADATA*) { return 0; }
inline int WSACleanup() { return 0; }
inline int GetAddrInfoW(const wchar_t* host, const wchar_t* port, const ADDRINFOW* hints, ADDRINFOW** found)
{
    return getaddrinfo(QString::fromWCharArray(host).toUtf8(), QString::fromWCharArray(port).toUtf8(), hints, found);
}
inline void FreeAddrInfoW(ADDRINFOW* list) { freeaddrinfo(list); }
inline int InetPtonW(int family, const wchar_t* text, void* to)
{
    return inet_pton(family, QString::fromWCharArray(text).toUtf8(), to);
}
// "127.0.0.1:8714"、"[::1]:443"
inline int WSAStringToAddressW(const wchar_t* text, int family, void*, sockaddr* to, int* length)
{
    const QString value = QString::fromWCharArray(text);
    const auto colon = value.lastIndexOf(u':');
    QString host = value.left(colon);
    if (host.startsWith(u'[') && host.endsWith(u']')) host = host.sliced(1, host.size() - 2);
    const auto port = htons(value.mid(colon + 1).toUShort());
    if (family == AF_INET) {
        auto* const v4 = reinterpret_cast<sockaddr_in*>(to);
        *v4 = {};
        v4->sin_family = AF_INET;
        v4->sin_port = port;
        *length = sizeof *v4;
        return inet_pton(family, host.toUtf8(), &v4->sin_addr) == 1 ? 0 : SOCKET_ERROR;
    }
    auto* const v6 = reinterpret_cast<sockaddr_in6*>(to);
    *v6 = {};
    v6->sin6_family = AF_INET6;
    v6->sin6_port = port;
    *length = sizeof *v6;
    return inet_pton(family, host.toUtf8(), &v6->sin6_addr) == 1 ? 0 : SOCKET_ERROR;
}

namespace winsock {
// select() 只容得下小于 FD_SETSIZE 的描述符，超出时当作没有可用的套接字。
inline SOCKET open(int family, int type, int protocol)
{
    const int fd = ::socket(family, type | SOCK_CLOEXEC, protocol);
    if (fd < FD_SETSIZE) return fd;
    ::close(fd);
    errno = EMFILE;
    return INVALID_SOCKET;
}
// Windows 关闭监听套接字会让阻塞中的 accept 返回，Linux 要先 shutdown。
inline int close(SOCKET s)
{
    ::shutdown(s, SHUT_RDWR);
    return ::close(s);
}
inline int send(SOCKET s, const char* data, int size, int flags) { return int(::send(s, data, size, flags | MSG_NOSIGNAL)); }
// Winsock 用第三个集合报告连接失败，Linux 则报告为可写并留下 SO_ERROR。
inline int select(int, fd_set* reads, fd_set* writes, fd_set* failed, const timeval* wait)
{
    std::optional<fd_set> asked;
    if (failed) { asked = *failed; FD_ZERO(failed); }
    timeval left = *wait;
    const int count = ::select(FD_SETSIZE, reads, writes, nullptr, &left);
    if (count < 0 && errno == EINTR) {
        for (auto* set : {reads, writes})
            if (set) FD_ZERO(set);
        return 0;
    }
    if (count <= 0 || !asked) return count;
    for (int fd = 0; fd < FD_SETSIZE; ++fd)
        if (FD_ISSET(fd, &*asked) && writes && FD_ISSET(fd, writes) && socketError(fd)) FD_SET(fd, failed);
    return count;
}
}
#define socket(...) winsock::open(__VA_ARGS__)
#define send(...) winsock::send(__VA_ARGS__)
#define select(...) winsock::select(__VA_ARGS__)
