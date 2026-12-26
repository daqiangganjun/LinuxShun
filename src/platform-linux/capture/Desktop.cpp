#include "Desktop.h"
#include "ScrollStream.h"
#include "WindowDecor.h"
#include "Grabber.h"
#include <mutex>
#include "Unsupported.h"

#include <KWayland/Client/plasmavirtualdesktop.h>
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/registry.h>
#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QEventLoop>
#include <QGuiApplication>
#include <QDeadlineTimer>
#include <sys/mman.h>
#include <sys/stat.h>
#include <QThread>
#include <thread>
#include <QScopeGuard>
#include <QtGui/qguiapplication_platform.h>
#include <algorithm>
#include <fcntl.h>
#include <numeric>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::capture {
QPoint Output::local(QPointF position) const
{
    return {qRound((position.x() - logical.x()) * pixels.width() / logical.width()),
            qRound((position.y() - logical.y()) * pixels.height() / logical.height())};
}

QRect Output::fromLogical(const QRect& rect) const
{
    const QRect part = rect.intersected(logical);
    if (part.isEmpty())
        return {};
    const QPoint first = local(part.topLeft());
    const QPoint end = local(part.topLeft() + QPoint(part.width(), part.height()));
    return {pixels.topLeft() + first, QSize(end.x() - first.x(), end.y() - first.y())};
}

// 保持同边对齐、负坐标和相邻屏的接缝。每块屏内使用原图像素，跨屏图不重采样。
void arrange(std::vector<Output>& outputs)
{
    std::vector<int> order(outputs.size());
    std::iota(order.begin(), order.end(), 0);
    for (bool x : {true, false}) {
        auto start = [x](QRect r) { return x ? r.x() : r.y(); };
        auto end = [x](QRect r) { return (x ? r.right() : r.bottom()) + 1; };
        std::ranges::sort(order, {}, [&](int i) { return start(outputs[i].logical); });
        auto side = [x](QRect r) { return x ? r.y() : r.x(); };
        auto last = [x](QRect r) { return x ? r.bottom() : r.right(); };
        int origin = 0;
        std::vector<bool> placed(outputs.size());
        for (int i : order) {
            if (placed[i])
                continue;
            // 另一轴相邻且起点对齐的输出形成同一排，位置由这一排的实际邻屏决定。
            std::vector<int> row{i};
            placed[i] = true;
            for (size_t k = 0; k < row.size(); ++k) {
                const auto r = outputs[row[k]].logical;
                for (int j : order) {
                    const auto s = outputs[j].logical;
                    if (!placed[j] && start(s) == start(r) && side(r) <= last(s) + 1 && side(s) <= last(r) + 1) {
                        row.push_back(j);
                        placed[j] = true;
                    }
                }
            }
            int pos = start(outputs[i].logical);
            for (int index : row) {
                const auto b = outputs[index].logical;
                for (const auto& before : outputs) {
                    const auto a = before.logical;
                    // 分数缩放的逻辑尺寸取整后，相邻两屏之间会差 1（2194 宽的屏右邻从 2195 起）。
                    const int gap = start(b) - end(a);
                    if (last(a) >= side(b) && last(b) >= side(a) && (gap == 0 || gap == 1))
                        pos = std::max(pos, end(before.pixels));
                }
            }
            for (int index : row) {
                if (x)
                    outputs[index].pixels.moveLeft(pos);
                else
                    outputs[index].pixels.moveTop(pos);
            }
            if (start(outputs[i].logical) == 0)
                origin = pos;
        }
        for (auto& out : outputs)
            out.pixels.translate(x ? -origin : 0, x ? 0 : -origin);
    }
}

std::vector<Output> currentOutputs()
{
    std::vector<Output> outputs;
    for (auto* screen : QGuiApplication::screens()) {
        const auto rect = screen->geometry();
        const auto scale = decor::screenScale(screen);
        outputs.push_back({screen, screen->name(), rect, QRect({}, rect.size() * scale), scale, {}});
    }
    arrange(outputs);
    return outputs;
}

const Output& nearest(const std::vector<Output>& outputs, QPoint pixel)
{
    return *std::ranges::min_element(outputs, {}, [=](const Output& o) {
        const QRect r = o.pixels;
        return (pixel - QPoint(qBound(r.left(), pixel.x(), r.right()), qBound(r.top(), pixel.y(), r.bottom()))).manhattanLength();
    });
}

namespace {
struct Transfer {
    int fd = -1;
    QDBusPendingReply<QVariantMap> reply;
    QImage image;
    ~Transfer() { if (fd >= 0) ::close(fd); }
};

}

QImage Output::allocateRaw(const QVariantMap& metadata)
{
    const int width = metadata.value(u"width"_s).toInt();
    const int height = metadata.value(u"height"_s).toInt();
    const int stride = metadata.value(u"stride"_s).toInt();
    const int format = metadata.value(u"format"_s).toInt();
    const double factor = metadata.value(u"scale"_s).toDouble();
    if (metadata.value(u"type"_s).toString() != u"raw" || metadata.value(u"screen"_s).toString() != name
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
    pixels.setSize({width, height});
    return buffer;
}

static bool transferFrames(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows)
{
    error.clear();
    if (outputs.empty()) {
        error = u"No Wayland outputs"_s;
        return false;
    }
    std::vector<Transfer> transfers(outputs.size());
    QEventLoop loop;
    const auto bus = QDBusConnection::sessionBus();
    for (int i = 0; i < int(outputs.size()); ++i) {
        auto& t = transfers[i];
        auto& output = outputs[i];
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
        request << output.name << QVariantMap{{u"native-resolution"_s, true}, {u"include-cursor"_s, cursor},
            {u"hide-caller-windows"_s, hideWindows}} << QVariant::fromValue(writer);
        t.reply = bus.asyncCall(request, 3000);
    }
    auto frames = outputs;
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
                t.image = frames[i].allocateRaw(t.reply.value());
                if (t.image.isNull()) {
                    error = u"Invalid ScreenShot2 frame metadata for %1"_s.arg(frames[i].name);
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
    outputs = std::move(frames);
    return true;
}

bool freeze(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows)
{
    outputs = currentOutputs();
    if (!transferFrames(outputs, cursor, error, hideWindows))
        return false;
    for (const auto& out : outputs) {
        if (!out.screen || out.screen->geometry() != out.logical || out.name != out.screen->name()
            || QGuiApplication::screens().size() != qsizetype(outputs.size()) || out.image.isNull()) {
            error = u"Output layout changed during CaptureScreen"_s;
            return false;
        }
    }
    arrange(outputs);
    return true;
}

struct Grabber::Worker {
    std::mutex mutex;
    std::vector<Output> outputs;
};

Grabber::Grabber() : m_worker(std::make_unique<Worker>()) { refresh(); }
Grabber::~Grabber() = default;
void Grabber::refresh()
{
    const std::lock_guard lock(m_worker->mutex);
    m_worker->outputs = currentOutputs();
}

std::unique_ptr<Grabber::Stream> Grabber::stream(const QRect& region)
{
    struct MonitorStream : Stream {
        Output output;
        QRect crop;
        bool hdr() const override { return false; }
        Frame next(quint64 after, int) override
        {
            std::vector<Output> frames{output};
            QString error;
            if (!transferFrames(frames, false, error, true) || frames.front().pixels.size() != output.pixels.size()) {
                qWarning() << "Long screenshot: frame failed" << error;
                return {};
            }
            auto image = frames.front().image.copy(crop).convertToFormat(QImage::Format_RGB32);
            image.setDevicePixelRatio(1);
            return {std::move(image), after + 1};
        }
    };
    const std::lock_guard lock(m_worker->mutex);
    auto stream = std::make_unique<MonitorStream>();
    stream->output = nearest(m_worker->outputs, region.center());
    stream->crop = region.translated(-stream->output.pixels.topLeft());
    const auto output = stream->output;
    const auto crop = stream->crop;
    return continuousStream(output, crop, std::move(stream));
}

using namespace KWayland::Client;
struct WindowList::Registry : KWayland::Client::Registry {
    QPointer<PlasmaWindowManagement> management;
    QPointer<PlasmaVirtualDesktopManagement> desktops;
};

WindowList::WindowList()
{
    auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!wayland)
        return;
    registry = new Registry;
    registry->setParent(this);
    connect(registry, &Registry::plasmaWindowManagementAnnounced, this, [this](quint32 name, quint32 version) {
        registry->management = registry->createPlasmaWindowManagement(name, version, registry);
    });
    connect(registry, &Registry::plasmaVirtualDesktopManagementAnnounced, this, [this](quint32 name, quint32 version) {
        registry->desktops = registry->createPlasmaVirtualDesktopManagement(name, version, registry);
    });
    registry->create(wayland->display());
    registry->setup();
}

QString WindowList::recordingWindow(const QRect& region) const
{
    if (registry && registry->management) {
        const auto outputs = currentOutputs();
        if (outputs.empty()) return {};
        const auto& screen=nearest(outputs,region.center());
        const auto order=registry->management->stackingOrderUuids();
        int rank=-1;
        QString id;
        for (auto* window : registry->management->windows()) {
            if (window->isMinimized() || !screen.logical.contains(window->geometry())
                || screen.fromLogical(window->geometry()) != region) continue;
            const int index=order.indexOf(window->uuid());
            if (window->isActive()) return QString::fromUtf8(window->uuid());
            if (index>rank) { rank=index; id=QString::fromUtf8(window->uuid()); }
        }
        return id;
    }
    return {};
}

std::vector<QRect> WindowList::snapshot(const std::vector<Output>& outputs, QRect* active) const
{
    std::vector<QRect> result;
    if (!registry || !registry->management) {
        unsupported("window snapping: check X-KDE-Wayland-Interfaces");
        return result;
    }
    QString desktop;
    if (registry->desktops) {
        for (auto* d : registry->desktops->desktops())
            if (d->isActive())
                desktop = d->id();
    }
    const auto order = registry->management->stackingOrderUuids();
    auto windows = registry->management->windows();
    std::stable_sort(windows.begin(), windows.end(), [&](auto* a, auto* b) {
        if (order.empty())
            return a->isActive() && !b->isActive();
        return order.indexOf(a->uuid()) > order.indexOf(b->uuid());
    });
    for (auto* window : windows) {
        if (window->isMinimized() || window->geometry().isEmpty()
            || (!desktop.isEmpty() && !window->isOnAllDesktops() && !window->plasmaVirtualDesktops().contains(desktop)))
            continue;
        for (const auto& output : outputs) {
            const QRect rect = output.fromLogical(window->geometry());
            if (rect.isEmpty())
                continue;
            if (window->isActive())
                *active |= rect;
            result.push_back(rect);
        }
    }
    return result;
}
}
