#include "AiScreen.h"
#include "../capture/Desktop.h"
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QEventLoop>
#include <QGuiApplication>
#include <QDeadlineTimer>
#include <QThread>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <QStandardPaths>
#include <QDir>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
using namespace Qt::StringLiterals;
namespace ws::capture {
#include "mcpTransfer.inc"
#include "mcpReadFrame.inc"
}
void ws::takeConfirmedScreen(QScreen* screen,const QString& label,std::function<void(mcp::ScreenshotTaken)> done)
{
    // 只请求用户确认的那一个输出，目标消失或几何改变时丢弃。
    std::vector<capture::Output> outputs{{screen,screen->name(),screen->geometry()}};
    QString error;
    if (!capture::transferFrames(outputs,false,error,false) || !outputs[0].screen ||
        outputs[0].screen->geometry()!=outputs[0].logical || outputs[0].screen->name()!=outputs[0].name) {
        qWarning() << "MCP CaptureScreen failed:" << error;
        done({u"Cannot capture that display. Check Plasma and the KWin ScreenShot2 desktop permission."_s});
        return;
    }
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QTemporaryFile file(dir+u"/linuxshun-XXXXXX.png");
    const auto& image=outputs[0].image;
    if (dir.isEmpty() || !file.open() || !image.save(&file,"PNG") || !file.flush())
        return done({u"Cannot save screenshot in the private runtime directory"_s});
    file.setAutoRemove(false);
    done({{},file.fileName(),image.width(),image.height(),label});
}
