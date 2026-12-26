#include "KdeCast.h"
#include "cast.h"

#include <QCoreApplication>
#include <QDeadlineTimer>

#include <cerrno>
#include <cstring>
#include <thread>
#include <poll.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::desktop::kde {
namespace {
// 每个投放自带一条连接，关闭连接即停止。
struct Session final : QObject {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    zkde_screencast_unstable_v1* service = nullptr;
    zkde_screencast_stream_unstable_v1* stream = nullptr;
    quint32 node = 0;
    QString failure;
    std::jthread watcher;
    ~Session() override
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
    bool connectService()
    {
        static const wl_registry_listener globals{
            [](void* data, wl_registry* registry, uint32_t name, const char* iface, uint32_t version) {
                if (!strcmp(iface,zkde_screencast_unstable_v1_interface.name) && version>=3)
                    static_cast<Session*>(data)->service = static_cast<zkde_screencast_unstable_v1*>(
                        wl_registry_bind(registry,name,&zkde_screencast_unstable_v1_interface,std::min(version,5u)));
            }, [](void*,wl_registry*,uint32_t){}
        };
        display = wl_display_connect(nullptr);
        if (!display) return false;
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry,&globals,this);
        return true;
    }
    template<class Ready> bool wait(Ready ready)
    {
        QDeadlineTimer deadline(4500);
        while (!ready() && !deadline.hasExpired()) {
            wl_display_flush(display);
            pollfd socket{wl_display_get_fd(display),POLLIN,0};
            if (poll(&socket,1,100)>0 && wl_display_dispatch(display)<0) return false;
        }
        return ready();
    }
};

QString unavailable() { return QObject::tr("无法连接 KWin 投放接口，请检查桌面文件和屏幕投放权限。"); }

class KdeCast final : public desktop::ScreenCast {
public:
    KdeCast()
    {
        Session probe;
        m_present = probe.connectService() && wl_display_roundtrip(probe.display) >= 0 && probe.service;
    }
    const char* name() const override { return "kde"; }
    Support support() const override
    {
        if (m_present) return {State::Ready, "ok", {}};
        return {State::Unsupported, "no-screencast", unavailable()};
    }
    quint32 features() const override { return m_present ? Region | Window | CursorMetadata : 0; }
    std::unique_ptr<QObject> open(const QRect& region, const QByteArray& window, int cursor, Stream& out,
                                  Support& result) override
    {
        static const zkde_screencast_stream_unstable_v1_listener events{
            [](void* data,auto*) { static_cast<Session*>(data)->failure = u"KWin closed stream"_s; },
            [](void* data,auto*,uint32_t node) { static_cast<Session*>(data)->node=node; },
            [](void* data,auto*,const char* reason) { static_cast<Session*>(data)->failure=QString::fromUtf8(reason); }
        };
        result = {State::Failed, "cast-unavailable", unavailable()};
        auto session = std::make_unique<Session>();
        if (!session->connectService() || !session->wait([&]{ return session->service!=nullptr; })) return {};
        const uint mode = cursor == 2 ? 4 : cursor == 1 ? 2 : 1;
        if (!window.isEmpty()) {
            session->stream=zkde_screencast_unstable_v1_stream_window(session->service,window.constData(),mode);
        } else {
            session->stream=zkde_screencast_unstable_v1_stream_region(session->service,region.x(),region.y(),
                region.width(),region.height(),wl_fixed_from_double(out.scale),mode);
        }
        if (!session->stream) return {};
        zkde_screencast_stream_unstable_v1_add_listener(session->stream,&events,session.get());
        if (!session->wait([&]{ return session->node || !session->failure.isEmpty(); }) || !session->node) {
            result = {State::Failed, "cast-failed",
                      QObject::tr("屏幕投放启动失败，请检查 PipeWire 和所选窗口。%1").arg(session->failure)};
            return {};
        }
        session->watcher=std::jthread([raw=session.get(), lost=out.lost](std::stop_token stop) {
            pollfd socket{wl_display_get_fd(raw->display),POLLIN,0};
            while (!stop.stop_requested()) {
                int ready=poll(&socket,1,80);
                if (ready<0 && errno==EINTR) continue;
                if (ready<0 || (ready>0 && (wl_display_dispatch(raw->display)<0 || !raw->failure.isEmpty()))) {
                    if (lost) lost();
                    break;
                }
            }
        });
        out.remote = -1;
        out.node = session->node;
        out.covers = region;
        result = {State::Ready, "ok", {}};
        return session;
    }
private:
    bool m_present = false;
};
}
std::unique_ptr<desktop::ScreenCast> makeScreenCast() { return std::make_unique<KdeCast>(); }
}
