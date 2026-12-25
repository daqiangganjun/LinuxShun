#include "LinuxStartup.h"
#include "../integration/FocusShortcut.h"
#include <QCoreApplication>
#include <QDBusConnection>
#include <QFileInfo>
#include <QProcess>
#include <QThread>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws {
// Qt 的主 Wayland 连接断掉时会直接退出。只在同一登录会话的合成器确实断开时恢复。
int watchCompositor(int argc, char** argv)
{
    QCoreApplication app(argc,argv);
    const auto parent = getppid();
    if (parent <= 1 || QFileInfo(u"/proc/%1/exe"_s.arg(parent)).canonicalFilePath() != app.applicationFilePath())
        return 2;
    auto* connection = wl_display_connect(nullptr);
    if (!connection) return 1;
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) qInfo("Session watcher connected");
    const auto socket = wl_display_get_fd(connection);
    pollfd channels[]{{STDIN_FILENO,POLLIN,0},{socket,0,0}};
    int events;
    do events = poll(channels,2,-1); while (events<0 && errno==EINTR);
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) qInfo("Session watcher event %d %d", channels[0].revents, channels[1].revents);
    if (events<=0 || (channels[0].revents&POLLIN)) return 0;
    // 主程序没有道别就断开，替它归还只该在文件对话框里占用的按键。
    if (channels[0].revents&POLLHUP && argc>2) integration::releaseFocusShortcuts(QString::fromUtf8(argv[2]));
    if (!(channels[1].revents & (POLLHUP|POLLERR))) {
        if (poll(&channels[1],1,250)<=0) return 0;
    }
    wl_display_disconnect(connection);
    if (!(channels[0].revents & POLLHUP)) {
        if (poll(channels,1,5000)<=0 || (channels[0].revents & POLLIN)) return 0;
    }
    for (int i=0; i<80; ++i) {
        QThread::msleep(125);
        if (auto* next=wl_display_connect(nullptr)) {
            wl_display_disconnect(next);
            if (!QDBusConnection::sessionBus().isConnected()) return 0;
            QStringList args{u"--background"_s};
            if (argc==4) args << u"--profile"_s << QString::fromUtf8(argv[3]);
            qunsetenv("LINUXSHUN_APP_TEST");
            qInfo("Restoring application after Wayland reconnection");
            return QProcess::startDetached(app.applicationFilePath(),args) ? 0 : 1;
        }
    }
    return 0;
}
}
