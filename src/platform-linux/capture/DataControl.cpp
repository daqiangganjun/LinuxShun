#include "Clipboard.h"
#include "ImageOrigin.h"
#include <QBuffer>
#include <QImageReader>
#include <atomic>
#include "control.h"
#include <QCoreApplication>
#include <QHash>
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
struct Control {
    wl_display* display = wl_display_connect(nullptr);
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    ext_data_control_manager_v1* manager = nullptr;
    ext_data_control_device_v1* device = nullptr;
    ext_data_control_source_v1* source = nullptr;
    ext_data_control_offer_v1* current = nullptr;
    QHash<ext_data_control_offer_v1*, QList<QByteArray>> offers;
    QByteArray payload;
    QByteArray origin;
    QByteArray rich;
    QByteArray bmp;
    bool monitor = false;
    bool primary = false;
    int sending = 0;
    bool finished = false;

    ~Control()
    {
        for (auto* offer : offers.keys())
            ext_data_control_offer_v1_destroy(offer);
        if (source) ext_data_control_source_v1_destroy(source);
        if (device) ext_data_control_device_v1_destroy(device);
        if (seat) wl_seat_destroy(seat);
        if (manager) ext_data_control_manager_v1_destroy(manager);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }

    void discard(ext_data_control_offer_v1* offer)
    {
        if (offer && offers.remove(offer))
            ext_data_control_offer_v1_destroy(offer);
    }

    bool connect()
    {
        if (!display)
            return false;
        static const wl_registry_listener globals{
            [](void* data, wl_registry* r, uint32_t name, const char* type, uint32_t) {
                auto& self = *static_cast<Control*>(data);
                if (!strcmp(type, "wl_seat") && !self.seat)
                    self.seat = static_cast<wl_seat*>(wl_registry_bind(r, name, &wl_seat_interface, 1));
                if (!strcmp(type, "ext_data_control_manager_v1"))
                    self.manager = static_cast<ext_data_control_manager_v1*>(
                        wl_registry_bind(r, name, &ext_data_control_manager_v1_interface, 1));
            },
            [](void*, wl_registry*, uint32_t) {}
        };
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &globals, this);
        if (wl_display_roundtrip(display) < 0 || !seat || !manager)
            return false;
        static const ext_data_control_offer_v1_listener formats{
            [](void* data, ext_data_control_offer_v1* offer, const char* type) {
                static_cast<Control*>(data)->offers[offer].append(type);
            }
        };
        static const ext_data_control_device_v1_listener listener{
            [](void* data, auto*, ext_data_control_offer_v1* offer) {
                static_cast<Control*>(data)->offers.insert(offer, {});
                ext_data_control_offer_v1_add_listener(offer, &formats, data);
            },
            [](void* data, auto*, ext_data_control_offer_v1* offer) {
                auto& self = *static_cast<Control*>(data);
                if (self.primary) return self.discard(offer);
                self.discard(std::exchange(self.current, offer));
                if (self.monitor)
                    ++serial;
            },
            [](void* data, auto*) { static_cast<Control*>(data)->finished = true; },
            [](void* data, auto*, ext_data_control_offer_v1* offer) {
                auto& self = *static_cast<Control*>(data);
                self.discard(self.primary ? std::exchange(self.current,offer) : offer);
            }
        };
        device = ext_data_control_manager_v1_get_data_device(manager, seat);
        ext_data_control_device_v1_add_listener(device, &listener, this);
        return wl_display_roundtrip(display) >= 0 && !finished;
    }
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

QByteArray receive(Control& control, const QByteArray& type, qsizetype limit, const std::function<void(qsizetype)>& progress = {})
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return {};
    auto closeRead = qScopeGuard([&] { ::close(fds[0]); });
    ext_data_control_offer_v1_receive(control.current, type.constData(), fds[1]);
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
    connection->monitor = true;
    auto* input = new QSocketNotifier(wl_display_get_fd(connection->display), QSocketNotifier::Read, qApp);
    QObject::connect(input, &QSocketNotifier::activated, input, [connection, input] {
        if (wl_display_dispatch(connection->display) < 0 || connection->finished)
            input->deleteLater();
        else
            wl_display_flush(connection->display);
    });
}
quint32 clipboardSequence() { return serial.load(); }

int holdSelection(const QByteArray& mime, const QByteArray& bytes, const std::function<void()>& ready, const QString& origin)
{
    Control control;
    if (!control.connect())
        return 4;
    static const ext_data_control_source_v1_listener listener{
        [](void* data, auto*, const char* type, int fd) { serve(*static_cast<Control*>(data), fd, type); },
        [](void* data, auto*) { static_cast<Control*>(data)->finished = true; }
    };
    control.payload = bytes;
    control.source = ext_data_control_manager_v1_create_data_source(control.manager);
    ext_data_control_source_v1_add_listener(control.source, &listener, &control);
    ext_data_control_source_v1_offer(control.source, mime.constData());
    if (mime == "image/png") {
        ext_data_control_source_v1_offer(control.source, "image/bmp");
    }
    if (origin==u"sync:secret") {
        ext_data_control_source_v1_offer(control.source,"application/x-kde-passwordManagerHint");
        ext_data_control_source_v1_offer(control.source,"x-kde-passwordManagerHint");
    }
    if (!origin.isEmpty()) {
        control.origin = origin.toUtf8();
        ext_data_control_source_v1_offer(control.source, kImageOriginMime);
    }
    if (mime == "text/html" || mime == "application/mathml+xml") {
        const auto split = bytes.indexOf('\0');
        if (split < 0)
            return 4;
        control.payload = bytes.first(split);
        control.rich = bytes.sliced(split + 1);
        ext_data_control_source_v1_offer(control.source, "text/plain");
    }
    if (mime == "text/plain" || mime == "text/html" || mime == "application/mathml+xml")
        ext_data_control_source_v1_offer(control.source, "text/plain;charset=utf-8");
    ext_data_control_device_v1_set_selection(control.device, control.source);
    if (wl_display_roundtrip(control.display) < 0 || (control.finished && !control.sending))
        return 4;
    if (!control.finished)
        ready();
    QSocketNotifier input(wl_display_get_fd(control.display), QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, [&] {
        if (wl_display_dispatch(control.display) < 0 || control.finished) {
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
    control.primary=true;
    if (!control.connect() || !control.current) return {};
    const auto formats=control.offers.value(control.current);
    for (const auto type: {"text/plain;charset=utf-8","text/plain"}) {
        if (formats.contains(type))
            return QString::fromUtf8(receive(control,type,64*1024)).trimmed();
    }
    return {};
}

Selection readSelection(const QByteArray& requested, const std::function<void(qsizetype)>& progress,bool skipSecret)
{
    Control control;
    if (!control.connect())
        return {.error = u"Wayland ext-data-control-v1 unavailable"_s};
    const auto formats = control.offers.value(control.current);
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
