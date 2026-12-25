#pragma once
#include "PluginIo.h"
#include <QCoreApplication>
#include <QFile>
#include <fcntl.h>
#include <spawn.h>
#include <poll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <signal.h>

inline void CloseHandle(HANDLE h){::close(pluginFd(h));}
namespace desktop {
inline bool openEditor(DWORD& pid,HANDLE& input,HANDLE& output)
{
    int in[2],out[2];
    if (pipe2(in,O_CLOEXEC)) return false;
    if (pipe2(out,O_CLOEXEC)) {close(in[0]);close(in[1]);return false;}
    auto path=QFile::encodeName(QCoreApplication::applicationDirPath()+QStringLiteral("/LinuxShunGesturesEditor"));
    char* args[]={path.data(),nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions,in[0],0);
    posix_spawn_file_actions_adddup2(&actions,out[1],1);
    pid_t child=0;
    int err=posix_spawn(&child,path.data(),&actions,nullptr,args,environ);
    posix_spawn_file_actions_destroy(&actions);
    close(in[0]);
    close(out[1]);
    if (err) {close(in[1]);close(out[0]);return false;}
    pid=child;
    input=GetStdHandle(in[1]);
    output=GetStdHandle(out[0]);
    return true;
}
inline void waitEditor(pid_t pid)
{
    while (waitpid(pid,nullptr,0)<0 && errno==EINTR) {}
}
inline HANDLE processHandle(pid_t pid){return GetStdHandle(syscall(SYS_pidfd_open,pid,0));}
inline void closeEditor(HANDLE handle)
{
    pollfd p{pluginFd(handle),POLLIN,0};
    if (poll(&p,1,2000)==0) syscall(SYS_pidfd_send_signal,p.fd,SIGKILL,nullptr,0);
    close(p.fd);
}
}
