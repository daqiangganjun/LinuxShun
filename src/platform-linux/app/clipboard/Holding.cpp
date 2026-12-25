#include "Holding.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QScopeGuard>
#include <poll.h>
#include <spawn.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>

void ws::handOffSelection(const QByteArray& marker,const QMap<QByteArray,QByteArray>& formats,const QString& folder)
{
    // 匿名文件只经继承的描述符传递，不在命令行或磁盘暂存内容。
    const int fd=memfd_create("clipboard",MFD_CLOEXEC);
    if (fd<0) { qWarning("Cannot allocate clipboard handoff"); return; }
    auto closeFile=qScopeGuard([&]{::close(fd);});
    QFile file;
    if (!file.open(fd,QIODevice::ReadWrite)) return;
    QDataStream stream(&file);
    stream << marker << formats << folder;
    if (stream.status()!=QDataStream::Ok || !file.flush() || !file.seek(0)) {
        qWarning("Cannot transfer clipboard formats");
        return;
    }
    int ack[2];
    if (pipe2(ack,O_CLOEXEC)) { qWarning("Clipboard owner pipe failed"); return; }
    auto exe=QFile::encodeName(QCoreApplication::applicationDirPath()+QStringLiteral("/LinuxShunClipboard"));
    char* argv[]{exe.data(),nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions,fd,STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions,ack[1],STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions,STDERR_FILENO,"/dev/null",O_WRONLY,0);
    pid_t child;
    const int error=posix_spawn(&child,exe.data(),&actions,nullptr,argv,environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(ack[1]);
    pollfd p{ack[0],POLLIN,0};
    char ok=0;
    if (error || poll(&p,1,1500)<=0 || ::read(ack[0],&ok,1)!=1 || ok!='1')
        qWarning("Clipboard owner did not confirm takeover (%d)",error);
    ::close(ack[0]);
}
