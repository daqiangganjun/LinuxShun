#include "ClipboardWin.h"
#include "Clipboard.h"
#include <QBuffer>
#include <QImage>
#include <QUrl>
#include "control.h"
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <cstring>

namespace shunsync {
namespace {
// 独立连接只订阅变更。实际取数仍使用截图插件的 MIME 与密码过滤。
class Monitor {
    wl_display* display=wl_display_connect(nullptr);
    wl_registry* registry=nullptr;
    wl_seat* seat=nullptr;
    ext_data_control_manager_v1* manager=nullptr;
    ext_data_control_device_v1* device=nullptr;
    bool finished=false;
public:
    unsigned revision=0;
    ~Monitor()
    {
        if (device) ext_data_control_device_v1_destroy(device);
        if (manager) ext_data_control_manager_v1_destroy(manager);
        if (seat) wl_seat_destroy(seat);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
    int fd() const { return wl_display_get_fd(display); }
    bool attach()
    {
        if (!display) return false;
        static const wl_registry_listener globals{
            [](void* data,wl_registry* r,uint32_t name,const char* type,uint32_t) {
                auto& self=*static_cast<Monitor*>(data);
                if (!self.seat && !std::strcmp(type,"wl_seat"))
                    self.seat=static_cast<wl_seat*>(wl_registry_bind(r,name,&wl_seat_interface,1));
                if (!self.manager && !std::strcmp(type,"ext_data_control_manager_v1"))
                    self.manager=static_cast<ext_data_control_manager_v1*>(wl_registry_bind(r,name,&ext_data_control_manager_v1_interface,1));
            },
            [](void*,wl_registry*,uint32_t){}
        };
        registry=wl_display_get_registry(display);
        wl_registry_add_listener(registry,&globals,this);
        if (wl_display_roundtrip(display)<0 || !seat || !manager) return false;
        static const ext_data_control_device_v1_listener listener{
            [](void*,auto*,ext_data_control_offer_v1*){},
            [](void* data,auto*,ext_data_control_offer_v1* offer){
                ++static_cast<Monitor*>(data)->revision;
                if (offer) ext_data_control_offer_v1_destroy(offer);
            },
            [](void* data,auto*){static_cast<Monitor*>(data)->finished=true;},
            [](void*,auto*,ext_data_control_offer_v1* offer){if (offer) ext_data_control_offer_v1_destroy(offer);}
        };
        device=ext_data_control_manager_v1_get_data_device(manager,seat);
        ext_data_control_device_v1_add_listener(device,&listener,this);
        return sync();
    }
    bool sync() { return wl_display_roundtrip(display)>=0 && !finished; }
    bool dispatch()
    {
        if (wl_display_dispatch(display)<0 || finished) return false;
        return wl_display_flush(display)>=0 || errno==EAGAIN;
    }
};

std::optional<Copied> selection(bool local)
{
    const auto data=ws::capture::readSelection({},{},true);
    if (data.bytes.isEmpty() || data.origin==u"sync:secret" || (local && data.origin==u"sync:local")) return {};
    Copied c;
    if (data.mime.startsWith("text/plain")) c.text=data.bytes.toStdString();
    else if (data.mime.startsWith("image/")) {
        auto image=QImage::fromData(data.bytes);
        QBuffer encoded;
        if (!encoded.open(QIODevice::WriteOnly) || !image.save(&encoded,"PNG")) return {};
        c.kind=Copied::Kind::Image;
        c.png=encoded.data().toStdString();
        c.width=image.width();
        c.height=image.height();
    } else if (data.mime=="text/uri-list") {
        c.kind=Copied::Kind::Files;
        for (auto& line:data.bytes.split('\n')) {
            auto url=QUrl::fromEncoded(line.trimmed());
            if (url.isLocalFile() && url.host().isEmpty()) c.files.push_back(url.toLocalFile().toStdWString());
        }
        if (c.files.empty()) return {};
    } else return {};
    return c;
}
}
ClipboardWin::ClipboardWin(CopiedHandler copied,std::function<void(const std::string&)> log,std::function<bool()> wanted)
    :m_copied(std::move(copied)),m_log(std::move(log)),m_wanted(std::move(wanted)) {}
ClipboardWin::~ClipboardWin(){stop();}
bool ClipboardWin::start()
{
    if (!qEnvironmentVariableIsSet("WAYLAND_DISPLAY")) return false;
    const std::lock_guard lock(m_state);
    if (m_thread.joinable()) return true;
    m_signal=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    if (m_signal<0) return false;
    stopping=false;
    enabled=watching && (!m_wanted || m_wanted());
    m_thread=std::thread([this]{listen();});
    return true;
}

void ClipboardWin::wake()
{
    if (m_signal<0) return;
    while (eventfd_write(m_signal,1)<0 && errno==EINTR) {}
}

void ClipboardWin::refreshWatching()
{
    const std::lock_guard lock(m_state);
    const bool next=watching && (!m_wanted || m_wanted());
    if (enabled.exchange(next)!=next) {
        ++generation;
        wake();
    }
}

void ClipboardWin::setWatching(bool on)
{
    watching=on;
    refreshWatching();
}

void ClipboardWin::listen()
{
    std::unique_ptr<Monitor> monitor;
    unsigned current=generation.load();
    while (!stopping) {
        if (enabled && !monitor) {
            monitor=std::make_unique<Monitor>();
            if (!monitor->attach()) break;
        }
        pollfd inputs[]{{m_signal,POLLIN,0},{monitor?monitor->fd():-1,POLLIN,0}};
        if (poll(inputs,2,-1)<0) {
            if (errno==EINTR) continue;
            break;
        }
        if (inputs[0].revents) {
            eventfd_t value;
            while (eventfd_read(m_signal,&value)<0 && errno==EINTR) {}
            monitor.reset();
            current=generation.load();
            continue;
        }
        if (!monitor || !inputs[1].revents) continue;
        auto revision=monitor->revision;
        if (!monitor->dispatch()) break;
        if (monitor->revision==revision || !enabled || current!=generation) continue;
        // 慢速读取时若又发生复制，丢掉旧结果并立即读取最新选择。
        while (enabled && !stopping && current==generation) {
            revision=monitor->revision;
            auto copy=selection(true);
            if (!monitor->sync()) {
                if (m_log) m_log("Wayland clipboard connection closed");
                return;
            }
            if (revision!=monitor->revision) continue;
            if (copy && current==generation && enabled && !stopping && (!m_wanted || m_wanted()))
                m_copied(std::move(*copy));
            break;
        }
    }
    if (!stopping && m_log) m_log("Wayland clipboard observation unavailable");
}

void ClipboardWin::stop()
{
    {
        const std::lock_guard lock(m_state);
        stopping=true;
        wake();
    }
    if (m_thread.joinable()) m_thread.join();
    const std::lock_guard lock(m_state);
    if (m_signal>=0) ::close(std::exchange(m_signal,-1));
}
std::optional<Copied> ClipboardWin::current(){return selection(false);}
bool ClipboardWin::putText(const std::string& text,const std::string&){return ws::capture::copySync('T',QByteArray::fromStdString(text));}
bool ClipboardWin::putImage(const Bytes& png,const std::string&){return ws::capture::copySync('I',QByteArray::fromStdString(png));}
bool ClipboardWin::putFiles(const std::vector<std::wstring>& paths,const std::string&)
{
    QByteArray urls;
    for (const auto& path:paths) urls+=QUrl::fromLocalFile(QString::fromStdWString(path)).toEncoded()+"\r\n";
    return ws::capture::copySync('F',urls);
}
bool ClipboardWin::putSecret(const std::string& text){return ws::capture::copySync('S',QByteArray::fromStdString(text));}
}
