#pragma once
#include <QProcess>
#include <QTimer>
#include <sys/socket.h>
#include <fcntl.h>
#include <unistd.h>

namespace ws::plugin {
// 独立于插件协议。只有宿主界面仍响应时才能保持独占。
class HostPulse {
    int pair[2]={-1,-1};
    QTimer timer;
public:
    ~HostPulse(){for (auto fd:pair) if (fd>=0) close(fd);}
    bool attach(QProcessEnvironment& env,QProcess& process)
    {
        if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0,pair)) return false;
        env.insert(QStringLiteral("WS_GESTURE_PULSE"),QString::number(pair[1]));
        QObject::connect(&process,&QProcess::started,&timer,[this]{
            close(std::exchange(pair[1],-1));
            timer.start(125);
        });
        QObject::connect(&timer,&QTimer::timeout,&timer,[this]{
            if (send(pair[0],"1",1,MSG_NOSIGNAL)!=1) timer.stop();
        });
        return true;
    }
    int inherited()const{return pair[1];}
};
}
