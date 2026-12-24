#pragma once
#include <windows.h>
#include <algorithm>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>

using SOCKET=int;
using WSAPOLLFD=pollfd;
using BOOL=int;
constexpr int INVALID_SOCKET=-1, SOCKET_ERROR=-1, SD_BOTH=SHUT_RDWR, SD_SEND=SHUT_WR, SD_RECEIVE=SHUT_RD;
constexpr int WSAEADDRINUSE=EADDRINUSE, WSAEACCES=EACCES, WSAEWOULDBLOCK=EWOULDBLOCK,
    WSAETIMEDOUT=ETIMEDOUT, WSAEINPROGRESS=EINPROGRESS, WSAEINTR=EINTR, WSAECONNRESET=ECONNRESET;
constexpr int TRUE=1,FALSE=0;
inline int WSAGetLastError() { return errno==EINPROGRESS ? EWOULDBLOCK:errno; }
inline int WSAPoll(pollfd* fds,unsigned n,int ms) { return poll(fds,n,ms); }
inline int ioctlsocket(int fd,int op,u_long* val) { int v=int(*val);return ioctl(fd,op,&v); }
inline int closesocket(int fd) { return close(fd); }
inline int getsockname(int fd,sockaddr* addr,int* size) { socklen_t n=*size; int r=getsockname(fd,addr,&n); *size=n; return r; }

inline int setsockopt(int fd,int level,int key,const char* opt,socklen_t n) {
    if (level==SOL_SOCKET && (key==SO_RCVTIMEO || key==SO_SNDTIMEO) && n==4) {
        unsigned ms; __builtin_memcpy(&ms,opt,4);
        timeval tv{ms/1000,ms%1000*1000};
        return ::setsockopt(fd,level,key,&tv,sizeof(tv));
    }
    return ::setsockopt(fd,level,key,static_cast<const void*>(opt),n);
}
inline int socketError(int fd)
{
    int error=0;
    socklen_t n=sizeof(error);
    return getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n)<0 ? errno : error;
}

constexpr int WSAEMFILE=EMFILE, WSAENOBUFS=ENOBUFS, WSAECONNREFUSED=ECONNREFUSED, WSAEMSGSIZE=EMSGSIZE;
