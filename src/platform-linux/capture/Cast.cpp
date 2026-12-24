#include "Cast.h"
#include "cast.h"
#include <QDeadlineTimer>
#include <QCoreApplication>
#include <poll.h>
#include <thread>
#include <wayland-client.h>

namespace ws::capture::recording {
using namespace Qt::StringLiterals;
struct Cast::Impl {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zkde_screencast_unstable_v1* service = nullptr;
    zkde_screencast_stream_unstable_v1* stream = nullptr;
    quint32 node = 0;
    QString failure;
    std::atomic_bool lost=false;
    std::jthread watcher;
    ~Impl()
    {
        if (watcher.joinable()) {
            watcher.request_stop();
            watcher.join();
        }
        if (stream) zkde_screencast_stream_unstable_v1_close(stream);
        if (service) zkde_screencast_unstable_v1_destroy(service);
        if (registry) wl_registry_destroy(registry);
        if (display) {
            wl_display_flush(display);
            wl_display_disconnect(display);
        }
    }
};
Cast::Cast() : d(std::make_unique<Impl>()) {}
Cast::~Cast() = default;
quint32 Cast::node() const { return d->node; }
bool Cast::interrupted() const { return d->lost; }
bool Cast::open(const Options& options,Control& control,QString& error)
{
    static const wl_registry_listener globals{
        [](void* data, wl_registry* registry, uint32_t name, const char* iface, uint32_t version) {
            if (!strcmp(iface,zkde_screencast_unstable_v1_interface.name) && version>=3)
                static_cast<Impl*>(data)->service = static_cast<zkde_screencast_unstable_v1*>(
                    wl_registry_bind(registry,name,&zkde_screencast_unstable_v1_interface,std::min(version,5u)));
        }, [](void*,wl_registry*,uint32_t){}
    };
    static const zkde_screencast_stream_unstable_v1_listener events{
        [](void* data,auto*) { static_cast<Impl*>(data)->failure = u"KWin closed stream"_s; },
        [](void* data,auto*,uint32_t node) { static_cast<Impl*>(data)->node=node; },
        [](void* data,auto*,const char* reason) { static_cast<Impl*>(data)->failure=QString::fromUtf8(reason); }
    };
    error = QObject::tr("无法连接 KWin 投放接口，请检查桌面文件和屏幕投放权限。");
    d->display = wl_display_connect(nullptr);
    if (!d->display) return false;
    d->registry=wl_display_get_registry(d->display);
    wl_registry_add_listener(d->registry,&globals,d.get());
    auto wait = [&](auto ready) {
        QDeadlineTimer deadline(4500);
        while (!ready() && !deadline.hasExpired()) {
            wl_display_flush(d->display);
            pollfd socket{wl_display_get_fd(d->display),POLLIN,0};
            if (poll(&socket,1,100)>0 && wl_display_dispatch(d->display)<0) return false;
        }
        return ready();
    };
    if (!wait([&]{return d->service!=nullptr;})) return false;
    const uint mode=options.cursor ? (options.cursorTrail ? 4 : 2) : 1;
    const QRect r=options.logicalRegion.isEmpty() ? options.region : options.logicalRegion;
    if (!options.windowId.isEmpty()) {
        d->stream=zkde_screencast_unstable_v1_stream_window(d->service,options.windowId.toUtf8().constData(),mode);
    } else {
        d->stream=zkde_screencast_unstable_v1_stream_region(d->service,r.x(),r.y(),r.width(),r.height(),
            wl_fixed_from_double(options.pointerScale),mode);
    }
    if (!d->stream) return false;
    zkde_screencast_stream_unstable_v1_add_listener(d->stream,&events,d.get());
    if (!wait([&]{ return d->node || !d->failure.isEmpty(); }) || !d->node) {
        error=QObject::tr("屏幕投放启动失败，请检查 PipeWire 和所选窗口。%1").arg(d->failure);
        return false;
    }
    d->watcher=std::jthread([this,&control](std::stop_token stop) {
        pollfd socket{wl_display_get_fd(d->display),POLLIN,0};
        while (!stop.stop_requested() && !control.stop) {
            int ready=poll(&socket,1,80);
            if (ready<0 && errno==EINTR) continue;
            if (ready<0 || (ready>0 && (wl_display_dispatch(d->display)<0 || !d->failure.isEmpty()))) {
                d->lost=true;
                control.stop=true;
                break;
            }
        }
    });
    error.clear();
    return true;
}
}
