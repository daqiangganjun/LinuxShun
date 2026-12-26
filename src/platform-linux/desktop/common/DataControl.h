#pragma once
// ext-data-control 与 wlr-data-control 的唯一一份协议代码。
#include "ext-data.h"
#include "wlr-data.h"
#include <QDeadlineTimer>
#include <QMap>
#include <QByteArray>
#include <QList>
#include <functional>
#include <memory>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace ws::control {
using Formats = QMap<QByteArray,QByteArray>;
// 两套协议的对象不能混用。由生成的类型和监听器在编译期分别检查。
#define DATA_CONTROL(prefix) \
    using Device = prefix##_data_control_device_v1; \
    using Source = prefix##_data_control_source_v1; \
    using Offer = prefix##_data_control_offer_v1; \
    using Manager = prefix##_data_control_manager_v1; \
    using DeviceListener = prefix##_data_control_device_v1_listener; \
    using SourceListener = prefix##_data_control_source_v1_listener; \
    using OfferListener = prefix##_data_control_offer_v1_listener; \
    static constexpr auto device = prefix##_data_control_manager_v1_get_data_device; \
    static constexpr auto source = prefix##_data_control_manager_v1_create_data_source; \
    static constexpr auto listen = prefix##_data_control_device_v1_add_listener; \
    static constexpr auto offers = prefix##_data_control_offer_v1_add_listener; \
    static constexpr auto sends = prefix##_data_control_source_v1_add_listener; \
    static constexpr auto receive = prefix##_data_control_offer_v1_receive; \
    static constexpr auto advertise = prefix##_data_control_source_v1_offer; \
    static constexpr auto select = prefix##_data_control_device_v1_set_selection; \
    static constexpr auto drop = prefix##_data_control_offer_v1_destroy; \
    static constexpr auto cancel = prefix##_data_control_source_v1_destroy; \
    static constexpr auto stop = prefix##_data_control_device_v1_destroy; \
    static constexpr auto release = prefix##_data_control_manager_v1_destroy; \
    static constexpr auto interface = &prefix##_data_control_manager_v1_interface;
struct Ext { DATA_CONTROL(ext) };
struct Wlr { DATA_CONTROL(zwlr) };
#undef DATA_CONTROL

inline bool transmit(int fd, const QByteArray& bytes,bool confirm=false)
{
    sigset_t blocked, was;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &blocked, &was);
    QDeadlineTimer deadline(3000);
    pollfd output{fd, POLLOUT, 0};
    qsizetype offset = 0;
    if (::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK) == 0) {
        while (offset < bytes.size() && !deadline.hasExpired()) {
            if (::poll(&output, 1, int(deadline.remainingTime())) <= 0) break;
            const auto n = ::write(fd, bytes.constData()+offset, bytes.size()-offset);
            if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (n <= 0) break;
            offset += n;
        }
    }
    // 写完并不表示对端已取走管道里的字节。不能核实排空时不触发恢复。
    bool consumed=!confirm;
    while (confirm && offset==bytes.size() && !deadline.hasExpired()) {
        int queued=-1;
        if (::ioctl(fd,FIONREAD,&queued)!=0) break;
        if (queued==0) {consumed=true;break;}
        pollfd gone{fd,0,0};
        if (::poll(&gone,1,3)>0) break;
    }
    ::close(fd);
    timespec zero{};
    if (!sigismember(&was, SIGPIPE)) sigtimedwait(&blocked, nullptr, &zero);
    pthread_sigmask(SIG_SETMASK, &was, nullptr);
    return consumed && offset==bytes.size();
}

struct Transfer {
    virtual ~Transfer() = default;
    virtual void receive(const QByteArray&, int) = 0;
    // order 为对外声明类型的顺序，有些应用取第一个认识的；空为按名称。
    virtual void publish(Formats,const QList<QByteArray>& order={}) = 0;
    virtual void clear() = 0;
    virtual void receivePrimary(const QByteArray&,int) = 0;
    virtual bool offered(bool primary) const = 0; // 当前有没有选区
    QList<QByteArray> primaryTypes;
    quint64 primaryNumber=0;
    QList<QByteArray> types;
};
template<class P,class State> struct Control final : Transfer {
    using Device = typename P::Device;
    using Source = typename P::Source;
    using Offer = typename P::Offer;
    State* owner;
    typename P::Manager* manager;
    Device* device;
    Offer* current = nullptr;
    Offer* primary = nullptr;
    QMap<Offer*,QList<QByteArray>> formats;
    QMap<Source*,Formats> sources;
    Source* active = nullptr;

    Control(State* state, uint32_t id, uint32_t version) : owner(state)
    {
        manager = static_cast<typename P::Manager*>(wl_registry_bind(owner->registry, id, P::interface, version));
        device = P::device(manager, owner->seat);
        static const typename P::DeviceListener listener {
            [](void* ptr, Device*, Offer* offer) {
                auto* self = static_cast<Control*>(ptr);
                static const typename P::OfferListener names {
                    [](void* ptr, Offer* o, const char* name) {
                        auto& list = static_cast<Control*>(ptr)->formats[o];
                        if (list.size() <= 512) list.append(name);
                        auto* self = static_cast<Control*>(ptr);
                        if (self->primary == o) self->primaryTypes=list;
                        if (self->current == o) {
                            self->types = list;
                            self->owner->lateFormat();
                        }
                    }};
                self->formats.insert(offer, {});
                P::offers(offer, &names, self);
            },
            [](void* ptr, Device*, Offer* offer) {
                auto* self = static_cast<Control*>(ptr);
                self->discard(self->current);
                self->current = offer;
                self->types = self->formats.value(offer);
                self->owner->selection();
            },
            [](void* ptr, Device*) {
                auto* self = static_cast<Control*>(ptr);
                self->owner->finished();
            },
            [](void* ptr, Device*, Offer* offer) {
                auto* self=static_cast<Control*>(ptr);
                self->discard(self->primary);
                self->primary=offer;
                self->primaryTypes=self->formats.value(offer);
                ++self->primaryNumber;
                if constexpr (requires { self->owner->primarySelection(); }) self->owner->primarySelection();
            }};
        P::listen(device, &listener, this);
    }
    void discard(Offer* offer)
    {
        if (offer) { formats.remove(offer); P::drop(offer); }
    }
    ~Control() override
    {
        for (auto* offer : formats.keys()) P::drop(offer);
        for (auto* source : sources.keys()) P::cancel(source);
        P::stop(device);
        P::release(manager);
    }
    void receive(const QByteArray& type, int fd) override
    {
        if (current) P::receive(current, type.constData(), fd);
    }
    void clear() override { P::select(device,nullptr); }
    bool offered(bool wantPrimary) const override { return wantPrimary ? primary!=nullptr : current!=nullptr; }
    void receivePrimary(const QByteArray& type,int fd) override
    {
        if (primary) P::receive(primary,type.constData(),fd);
    }
    void publish(Formats data,const QList<QByteArray>& order) override
    {
        auto* source = P::source(manager);
        static const typename P::SourceListener listener {
            [](void* ptr, Source* source, const char* name, int fd) {
                auto* self = static_cast<Control*>(ptr);
                const QByteArray type(name);
                self->owner->send(type,self->sources.value(source),fd,self->active==source);
            },
            [](void* ptr, Source* source) {
                auto* self = static_cast<Control*>(ptr);
                if (self->active==source) {
                    self->active=nullptr;
                    self->owner->cancelled();
                }
                self->sources.remove(source);
                P::cancel(source);
            }};
        active=source;
        sources.insert(source, data);
        P::sends(source, &listener, this);
        for (const auto& type : order.isEmpty() ? data.keys() : order) P::advertise(source, type.constData());
        P::select(device, source);
    }
};

// 注册表里与剪贴板有关的全局对象。自带注册表监听的使用者在回调里调 add。
struct Globals {
    uint32_t ext=0, wlr=0, version=1;
    void add(uint32_t id,const char* name,uint32_t v)
    {
        if (!qstrcmp(name,Ext::interface->name)) ext=id;
        if (!qstrcmp(name,Wlr::interface->name)) {wlr=id; version=qMin(v,2u);}
    }
};
// 优先 ext，没有再用 wlr。State 提供 registry 和 seat。
template<class State> std::unique_ptr<Transfer> attach(State* state,const Globals& globals)
{
    if (!state->seat) return {};
    if (globals.ext) return std::make_unique<Control<Ext,State>>(state,globals.ext,1);
    if (globals.wlr) return std::make_unique<Control<Wlr,State>>(state,globals.wlr,globals.version);
    return {};
}

class Device;
// 临时开一个窗口拿焦点来读写。拿不到焦点时返回空。
std::unique_ptr<Transfer> borrowFocus(Device& device);

// 现成的使用者：自己的注册表和设备。回调在派发该连接的线程上。
class Device {
public:
    std::function<void()> onSelection, onPrimary, onCancelled;
    // current：请求来自仍是选区的那个来源。
    std::function<void(const QByteArray& type,const Formats& data,int fd,bool current)> onSend;
    wl_display* display=nullptr;
    wl_registry* registry=nullptr;
    wl_seat* seat=nullptr;
    Globals globals;
    std::unique_ptr<Transfer> transfer;
    bool ended=false; // 合成器收回了设备

    Device() = default;
    Device(const Device&) = delete;
    ~Device();
    // external 为空时另开一条连接，避免和 Qt 的事件队列互等。
    bool open(wl_display* external=nullptr,bool wlrOnly=false);
    // 没有 data-control 时改用临时窗口。只用于用户发起的一次读写，观察变化不能用。
    bool openForUse();
    bool sync();
    bool dispatch();

    void finished() { ended=true; }
    void cancelled() { if (onCancelled) onCancelled(); }
    void selection() { if (onSelection) onSelection(); }
    void primarySelection() { if (onPrimary) onPrimary(); }
    void lateFormat() {}
    void send(const QByteArray& type,const Formats& data,int fd,bool current)
    {
        if (onSend) onSend(type,data,fd,current);
        else ::close(fd);
    }
private:
    bool link(wl_display* external);
    bool m_owned=false;
};
}
