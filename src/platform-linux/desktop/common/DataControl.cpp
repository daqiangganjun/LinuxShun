#include "DataControl.h"
#include "../ClipboardControl.h"
#include "../Select.h"

#include <QSocketNotifier>
#include <cerrno>
#include <cstring>

namespace ws::control {
Device::~Device()
{
    transfer.reset();
    if (seat) wl_seat_destroy(seat);
    if (registry) wl_registry_destroy(registry);
    if (display && m_owned) wl_display_disconnect(display);
}
bool Device::link(wl_display* external)
{
    m_owned=!external;
    display=external ? external : wl_display_connect(nullptr);
    if (!display) return false;
    static const wl_registry_listener listener {
        [](void* ptr,wl_registry* r,uint32_t id,const char* name,uint32_t v) {
            auto& self=*static_cast<Device*>(ptr);
            self.globals.add(id,name,v);
            if (!self.seat && !std::strcmp(name,wl_seat_interface.name))
                self.seat=static_cast<wl_seat*>(wl_registry_bind(r,id,&wl_seat_interface,1));
        },
        [](void*,wl_registry*,uint32_t) {}};
    registry=wl_display_get_registry(display);
    wl_registry_add_listener(registry,&listener,this);
    return wl_display_roundtrip(display)>=0;
}
// 直接连接的使用者也要认强制停用，否则测不出没有这个协议的桌面。
static bool disabled() { return desktop::detail::forced(desktop::ClipboardControl::kId)=="none"; }
bool Device::open(wl_display* external,bool wlrOnly)
{
    if (disabled() || !link(external)) return false;
    if (wlrOnly) globals.ext=0;
    transfer=attach(this,globals);
    return transfer && sync();
}
bool Device::openForUse()
{
    if (!link(nullptr)) return false;
    if (!disabled()) transfer=attach(this,globals);
    if (!transfer && seat) transfer=borrowFocus(*this);
    return transfer && sync();
}
bool Device::sync() { return wl_display_roundtrip(display)>=0 && !ended; }
bool Device::dispatch()
{
    if (wl_display_dispatch(display)<0 || ended) return false;
    return wl_display_flush(display)>=0 || errno==EAGAIN;
}
}

namespace ws::desktop {
namespace {
using namespace Qt::StringLiterals;
class DataControl final : public ClipboardControl {
public:
    explicit DataControl(bool wlr) : m_wlr(wlr)
    {
        if (!m_device.open(nullptr, wlr) || (!wlr && !m_device.globals.ext)) {
            m_device.transfer.reset();
            return;
        }
        m_device.onSelection=[this] { emit selectionChanged(false); };
        m_device.onPrimary=[this] { emit selectionChanged(true); };
        m_device.onSend=[](const QByteArray& type,const control::Formats& data,int fd,bool) {
            control::transmit(fd,data.value(type));
        };
        auto* input=new QSocketNotifier(wl_display_get_fd(m_device.display),QSocketNotifier::Read,this);
        connect(input,&QSocketNotifier::activated,this,[this,input] {
            if (!m_device.dispatch()) {
                input->setEnabled(false);
                m_device.transfer.reset();
                emit supportChanged();
            }
        });
    }
    const char* name() const override { return m_wlr ? "wlr" : "ext"; }
    Support support() const override
    {
        if (m_device.transfer) return {State::Ready,"ok",{}};
        return {State::Unsupported,"no-data-control",u"当前桌面不允许后台读取剪贴板。"_s};
    }
    quint32 features() const override { return m_device.transfer ? Primary : 0; }
    QList<QByteArray> types(bool primary) const override
    {
        if (!m_device.transfer) return {};
        return primary ? m_device.transfer->primaryTypes : m_device.transfer->types;
    }
    void receive(const QByteArray& type,int fd,bool primary) override
    {
        if (m_device.transfer) {
            if (primary) m_device.transfer->receivePrimary(type,fd);
            else m_device.transfer->receive(type,fd);
            wl_display_flush(m_device.display);
        }
        ::close(fd);
    }
    void publish(const Formats& data) override
    {
        if (!m_device.transfer) return;
        m_device.transfer->publish(data);
        wl_display_flush(m_device.display);
    }
    void clear() override
    {
        if (!m_device.transfer) return;
        m_device.transfer->clear();
        wl_display_flush(m_device.display);
    }
private:
    control::Device m_device;
    bool m_wlr;
};
}
std::unique_ptr<ClipboardControl> makeExtClipboard() { return std::make_unique<DataControl>(false); }
std::unique_ptr<ClipboardControl> makeWlrClipboard() { return std::make_unique<DataControl>(true); }
}
