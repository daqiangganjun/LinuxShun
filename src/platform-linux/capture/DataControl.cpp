#include "Clipboard.h"
#include "ImageOrigin.h"
#include <QBuffer>
#include <QImageReader>
#include <atomic>
#include "desktop/common/DataControl.h"
#include <QCoreApplication>
#include <QScopeGuard>
#include <QSocketNotifier>
#include <QTimer>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace ws::capture {
namespace {
// 使用独立连接，避免和 Qt 的 Wayland 事件队列互等。
std::atomic<quint32> serial{1};
// 独立连接上的数据设备，加上持有选区时要发的内容。
struct Control : ws::control::Device {
    QByteArray payload;
    QByteArray origin;
    QByteArray rich;
    QByteArray bmp;
    int sending = 0;
    bool finished = false;
    bool connect(bool use = false) { return use ? openForUse() : open(); }
};

void serve(Control& control, int fd, const char* type)
{
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        ::close(fd);
        return;
    }
    QByteArray bytes = control.payload;
    if (!strcmp(type, "text/html") || !strcmp(type, "application/mathml+xml"))
        bytes = control.rich;
    if (!strcmp(type,"application/x-kde-passwordManagerHint") || !strcmp(type,"x-kde-passwordManagerHint")) bytes="secret";
    if (!strcmp(type, kImageOriginMime))
        bytes = control.origin;
    if (!strcmp(type, "image/bmp")) {
        if (control.bmp.isEmpty()) {
            QBuffer buffer(&control.bmp);
            buffer.open(QIODevice::WriteOnly);
            QImageReader::setAllocationLimit(512);
            QImage::fromData(bytes, "PNG").save(&buffer, "BMP");
        }
        bytes = control.bmp;
    }
    ++control.sending;
    auto* writable = new QSocketNotifier(fd, QSocketNotifier::Write);
    auto* idle = new QTimer(writable);
    idle->setSingleShot(true);
    idle->setInterval(5000);
    QObject::connect(writable, &QObject::destroyed, [fd, &control] {
        ::close(fd);
        if (--control.sending == 0 && control.finished)
            QCoreApplication::quit();
    });
    QObject::connect(idle, &QTimer::timeout, writable, &QObject::deleteLater);
    idle->start();
    QObject::connect(writable, &QSocketNotifier::activated, writable, [fd, bytes, writable, idle, pos = qsizetype(0)]() mutable {
        const auto n = ::write(fd, bytes.constData() + pos, bytes.size() - pos);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (n <= 0 || (pos += n) == bytes.size()) {
            writable->setEnabled(false);
            writable->deleteLater();
        } else {
            idle->start();
        }
    });
}

QByteArray receive(Control& control, const QByteArray& type, qsizetype limit, const std::function<void(qsizetype)>& progress = {}, bool primary = false)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return {};
    auto closeRead = qScopeGuard([&] { ::close(fds[0]); });
    if (primary) control.transfer->receivePrimary(type, fds[1]);
    else control.transfer->receive(type, fds[1]);
    ::close(fds[1]);
    if (wl_display_flush(control.display) < 0)
        return {};
    QByteArray bytes;
    pollfd pfd{fds[0], POLLIN, 0};
    for (;;) {
        const int rc = poll(&pfd, 1, 5000);
        if (rc < 0 && errno == EINTR)
            continue;
        if (rc <= 0)
            return {};
        char buf[65536];
        const auto n = ::read(fds[0], buf, sizeof buf);
        if (!n)
            return bytes;
        if (n < 0 || bytes.size() + n > limit)
            return {};
        bytes.append(buf, n);
        if (progress)
            progress(bytes.size());
    }
}
}

// 只跟踪 selection 的代次。内容仅在用户要求贴图时读取。
void observeClipboard()
{
    auto connection = std::make_shared<Control>();
    if (!connection->connect()) {
        qWarning("Wayland clipboard observation unavailable");
        return;
    }
    connection->onSelection = [] { ++serial; }; // 连接时已有的内容不算一次变化
    auto* input = new QSocketNotifier(wl_display_get_fd(connection->display), QSocketNotifier::Read, qApp);
    QObject::connect(input, &QSocketNotifier::activated, input, [connection, input] {
        if (!connection->dispatch())
            input->deleteLater();
    });
}
quint32 clipboardSequence() { return serial.load(); }

int holdSelection(const QByteArray& mime, const QByteArray& bytes, const std::function<void()>& ready, const QString& origin)
{
    Control control;
    if (!control.connect(true))
        return 4;
    // 只登记类型名，内容在对方请求时由 serve 生成。
    QList<QByteArray> offered {mime};
    control.payload = bytes;
    if (mime == "image/png")
        offered.append("image/bmp");
    if (origin==u"sync:secret") {
        offered.append("application/x-kde-passwordManagerHint");
        offered.append("x-kde-passwordManagerHint");
    }
    if (!origin.isEmpty()) {
        control.origin = origin.toUtf8();
        offered.append(kImageOriginMime);
    }
    if (mime == "text/html" || mime == "application/mathml+xml") {
        const auto split = bytes.indexOf('\0');
        if (split < 0)
            return 4;
        control.payload = bytes.first(split);
        control.rich = bytes.sliced(split + 1);
        offered.append("text/plain");
    }
    if (mime == "text/plain" || mime == "text/html" || mime == "application/mathml+xml")
        offered.append("text/plain;charset=utf-8");
    control.onSend = [&control](const QByteArray& type, const ws::control::Formats&, int fd, bool) {
        serve(control, fd, type.constData());
    };
    control.onCancelled = [&control] { control.finished = true; };
    ws::control::Formats names;
    for (const auto& type : offered) names.insert(type, {});
    control.transfer->publish(std::move(names), offered);
    if (wl_display_roundtrip(control.display) < 0 || (control.finished && !control.sending))
        return 4;
    if (!control.finished)
        ready();
    QSocketNotifier input(wl_display_get_fd(control.display), QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, [&] {
        if (wl_display_dispatch(control.display) < 0 || control.finished || control.ended) {
            control.finished = true;
            input.setEnabled(false);
            if (!control.sending)
                QCoreApplication::quit();
        } else
            wl_display_flush(control.display);
    });
    return QCoreApplication::exec();
}

QString selectedWords()
{
    Control control;
    if (!control.connect() || !control.transfer->offered(true)) return {};
    const auto formats=control.transfer->primaryTypes;
    for (const auto type: {"text/plain;charset=utf-8","text/plain"}) {
        if (formats.contains(type))
            return QString::fromUtf8(receive(control,type,64*1024,{},true)).trimmed();
    }
    return {};
}

Selection readSelection(const QByteArray& requested, const std::function<void(qsizetype)>& progress,bool skipSecret)
{
    Control control;
    // 后台同步（skipSecret）不能打断用户，只在有接口时读。
    if (!control.connect(!skipSecret))
        return {.error = u"Clipboard not readable: no ext-data-control-v1 and no keyboard focus"_s};
    const auto formats = control.transfer->types;
    if (skipSecret && (formats.contains("application/x-kde-passwordManagerHint") || formats.contains("x-kde-passwordManagerHint"))) return {};
    QByteArray type;
    for (const char* candidate : {"image/png", "image/jpeg", "image/webp", "image/bmp", "text/uri-list",
             "text/plain;charset=utf-8", "text/plain", "text/html", "application/mathml+xml"}) {
        if ((requested.isEmpty() || requested == candidate) && formats.contains(candidate)) {
            type = candidate;
            break;
        }
    }
    if (type.isEmpty())
        return {};
    QString origin;
    if (formats.contains(kImageOriginMime))
        origin = QString::fromUtf8(receive(control, kImageOriginMime, 256).split('\0').first());
    auto data = receive(control, type, 512LL << 20, progress);
    if (data.isEmpty())
        return {.error = u"Clipboard payload missing or stalled"_s};
    return {type, data, {}, origin};
}
}
