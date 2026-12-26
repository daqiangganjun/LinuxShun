#include "ScreenShot2.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QScopeGuard>
#include <QThread>

#include <cerrno>
#include <cstring>
#include <thread>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::desktop::kde {
namespace {
struct Transfer {
    int fd = -1;
    QString output;
    QDBusPendingReply<QVariantMap> reply;
    QImage image;
    ~Transfer() { if (fd >= 0) ::close(fd); }
};
}

QImage rawFrame(const QVariantMap& metadata, const QString& output, const QSize& logical, qreal& scale)
{
    const int width = metadata.value(u"width"_s).toInt();
    const int height = metadata.value(u"height"_s).toInt();
    const int stride = metadata.value(u"stride"_s).toInt();
    const int format = metadata.value(u"format"_s).toInt();
    const double factor = metadata.value(u"scale"_s).toDouble();
    if (metadata.value(u"type"_s).toString() != u"raw" || metadata.value(u"screen"_s).toString() != output
        || width < 1 || height < 1 || stride < 1 || qint64(stride) * height > (512LL << 20)
        || format <= QImage::Format_Invalid || format >= QImage::NImageFormats
        || !(factor > 0 && factor <= 16) || std::abs(width - logical.width() * factor) > factor + 1
        || std::abs(height - logical.height() * factor) > factor + 1)
        return {};
    const auto type = QImage::Format(format);
    const int depth = QImage::toPixelFormat(type).bitsPerPixel();
    if (depth < 24 || qint64(width) * depth > qint64(stride) * 8 || stride % 4)
        return {};
    auto* data = new (std::nothrow) uchar[qsizetype(stride) * height];
    if (!data)
        return {};
    QImage buffer(data, width, height, stride, type, [](void* p) { delete[] static_cast<uchar*>(p); }, data);
    if (buffer.isNull()) {
        delete[] data;
        return {};
    }
    scale = factor;
    return buffer;
}

namespace {
bool transfer(const QList<QScreen*>& screens, bool cursor, bool hideOwn, QList<Shot>& shots, QString& error)
{
    std::vector<Transfer> transfers(screens.size());
    QEventLoop loop;
    const auto bus = QDBusConnection::sessionBus();
    std::vector<Shot> frames;
    frames.reserve(screens.size());
    for (auto* screen : screens) {
        if (!screen) {
            error = u"Output layout changed during CaptureScreen"_s;
            return false;
        }
        auto& t = transfers[frames.size()];
        frames.push_back({screen, screen->geometry(), 1, {}});
        t.output = screen->name();
        // KWin 6.6 的非阻塞管道在最后一段可能少写 4096 字节。
        // 保持 CaptureScreen 的 fd 接口，每屏独立匿名内存文件，不落盘。
        t.fd = ::memfd_create("linuxshun-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (t.fd < 0) {
            error = u"ScreenShot2 memfd: "_s + QString::fromUtf8(strerror(errno));
            return false;
        }
        QDBusUnixFileDescriptor writer(t.fd);
        auto request = QDBusMessage::createMethodCall(u"org.kde.KWin.ScreenShot2"_s, u"/org/kde/KWin/ScreenShot2"_s,
            u"org.kde.KWin.ScreenShot2"_s, u"CaptureScreen"_s);
        request << t.output << QVariantMap{{u"native-resolution"_s, true}, {u"include-cursor"_s, cursor},
            {u"hide-caller-windows"_s, hideOwn}} << QVariant::fromValue(writer);
        t.reply = bus.asyncCall(request, 3000);
    }
    bool completed = false;
    std::jthread drain([&](std::stop_token stop) {
        const auto wake = qScopeGuard([&] { QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection); });
        try {
            for (size_t i = 0; i < transfers.size(); ++i) {
                auto& t = transfers[i];
                t.reply.waitForFinished();
                if (t.reply.isError()) {
                    const auto failure = t.reply.error();
                    error = u"CaptureScreen: %1 (%2). Check the installed desktop entry and its Exec path."_s
                        .arg(failure.name(), failure.message());
                    return;
                }
                t.image = rawFrame(t.reply.value(), t.output, frames[i].logical.size(), frames[i].scale);
                if (t.image.isNull()) {
                    error = u"Invalid ScreenShot2 frame metadata for %1"_s.arg(t.output);
                    return;
                }
                // D-Bus 传递的描述符共享写偏移。元数据可能先到，等写完才封存和读取。
                const auto expected = t.image.sizeInBytes();
                QDeadlineTimer idle(3000);
                off_t last = 0;
                for (;;) {
                    const auto pos = ::lseek(t.fd, 0, SEEK_CUR);
                    if (pos == expected)
                        break;
                    if (stop.stop_requested() || pos < last || pos > expected || idle.hasExpired()) {
                        error = u"ScreenShot2 incomplete frame: %1/%2"_s.arg(pos).arg(expected);
                        return;
                    }
                    if (pos > last)
                        idle = QDeadlineTimer(3000);
                    last = pos;
                    QThread::msleep(1);
                }
                struct stat st{};
                if (::fcntl(t.fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE) < 0 ||
                    ::fstat(t.fd, &st) || st.st_size != expected) {
                    error = u"ScreenShot2 frame length or seal invalid"_s;
                    return;
                }
                for (qsizetype offset = 0; offset < expected;) {
                    const auto n = ::pread(t.fd, t.image.bits() + offset, expected - offset, offset);
                    if (n < 0 && errno == EINTR)
                        continue;
                    if (n <= 0) {
                        error = u"ScreenShot2 pixel read failed"_s;
                        return;
                    }
                    offset += n;
                }
                frames[i].image = std::move(t.image).convertToFormat(QImage::Format_RGB32);
            }
            completed = true;
        } catch (...) {
            error = u"ScreenShot2 pixel transfer failed"_s;
        }
    });
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    drain.request_stop();
    drain.join();
    if (!completed) {
        if (error.isEmpty())
            error = u"ScreenShot2 interrupted"_s;
        return false;
    }
    shots = {std::make_move_iterator(frames.begin()), std::make_move_iterator(frames.end())};
    return true;
}


class ScreenShot2 final : public desktop::ScreenGrab {
public:
    ScreenShot2()
    {
        const auto bus = QDBusConnection::sessionBus();
        m_present = bus.isConnected() && bus.interface()->isServiceRegistered(u"org.kde.KWin.ScreenShot2"_s).value();
    }
    const char* name() const override { return "kde"; }
    Support support() const override
    {
        if (m_present) return {State::Ready, "ok", {}};
        return {State::Unsupported, "no-screenshot2", u"当前桌面没有提供 KWin 截图接口。"_s};
    }
    quint32 features() const override { return m_present ? Silent | PerScreen | ChooseCursor | HideOwnWindows : 0; }
    void grab(const QList<QScreen*>& screens, bool cursor, bool hideOwn,
              std::function<void(QList<Shot>, Support)> done) override
    {
        QList<Shot> shots;
        QString error;
        // 失败原因原样带出，是给日志和诊断包看的英文。
        if (transfer(screens, cursor, hideOwn, shots, error)) done(std::move(shots), {State::Ready, "ok", {}});
        else done({}, {State::Failed, "capture-failed", error});
    }
private:
    bool m_present = false;
};
}
std::unique_ptr<desktop::ScreenGrab> makeScreenGrab() { return std::make_unique<ScreenShot2>(); }
}
