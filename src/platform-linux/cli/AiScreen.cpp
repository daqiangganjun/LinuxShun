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
#include <QBuffer>
#include "ScreenFiles.h"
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
void ws::takeConfirmedScreen(QScreen* screen,const QString& label,std::weak_ptr<mcp::ScreenFiles> files,quint64 generation,
                             std::function<void(mcp::ScreenshotTaken)> done)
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
    auto active=files.lock();
    if (!active || active->generation!=generation) return;
    const auto& image=outputs[0].image;
    QBuffer png;
    if (!png.open(QIODevice::WriteOnly) || !image.save(&png,"PNG"))
        return done({u"Cannot encode screenshot"_s});
    const auto path=active->save(png.data());
    if (path.isEmpty()) return done({u"Cannot save screenshot. Check runtime storage or retry after 30 seconds (16 files, 64 MiB limit)."_s});
    done({{},path,image.width(),image.height(),label});
}
