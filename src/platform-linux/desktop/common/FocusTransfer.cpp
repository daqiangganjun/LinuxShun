// 没有 data-control 的桌面（GNOME）只让持有焦点的窗口读写剪贴板。
// 开一个 1x1 的透明窗口拿一下焦点：写完立即收起，读的一直留到读完。
#include "DataControl.h"
#include "xdg-shell.h"

#include <cstring>
#include <sys/mman.h>

namespace ws::control {
namespace {
constexpr int kFocusMs=1500;

class FocusTransfer final : public Transfer {
public:
    explicit FocusTransfer(Device& device) : d(device)
    {
        static const wl_registry_listener found {
            [](void* ptr,wl_registry* r,uint32_t id,const char* name,uint32_t) {
                auto& self=*static_cast<FocusTransfer*>(ptr);
                const auto bind=[&](auto*& object,const wl_interface& type) {
                    if (!object && !std::strcmp(name,type.name))
                        object=static_cast<std::remove_reference_t<decltype(object)>>(wl_registry_bind(r,id,&type,1));
                };
                bind(self.compositor,wl_compositor_interface);
                bind(self.shm,wl_shm_interface);
                bind(self.shell,xdg_wm_base_interface);
                bind(self.manager,wl_data_device_manager_interface);
            },
            [](void*,wl_registry*,uint32_t) {}};
        registry=wl_display_get_registry(d.display);
        wl_registry_add_listener(registry,&found,this);
        wl_display_roundtrip(d.display);
    }
    ~FocusTransfer() override
    {
        withdraw();
        for (auto* offer : formats.keys()) wl_data_offer_destroy(offer);
        if (source) wl_data_source_destroy(source);
        if (data) wl_data_device_destroy(data);
        if (keyboard) wl_keyboard_destroy(keyboard);
        if (manager) wl_data_device_manager_destroy(manager);
        if (shell) xdg_wm_base_destroy(shell);
        if (shm) wl_shm_destroy(shm);
        if (compositor) wl_compositor_destroy(compositor);
        wl_registry_destroy(registry);
        wl_display_flush(d.display);
    }
    bool take()
    {
        if (!compositor || !shm || !shell || !manager) return false;
        listen();
        show();
        QDeadlineTimer deadline(kFocusMs);
        while (!serial) {
            if (!wait(int(deadline.remainingTime()))) return false;
        }
        return wl_display_roundtrip(d.display)>=0;
    }

    void receive(const QByteArray& type,int fd) override
    {
        if (current) wl_data_offer_receive(current,type.constData(),fd);
    }
    void receivePrimary(const QByteArray&,int) override {}
    bool offered(bool primary) const override { return !primary && current; }
    void clear() override { wl_data_device_set_selection(data,nullptr,serial); }
    void publish(Formats content,const QList<QByteArray>& order) override
    {
        static const wl_data_source_listener listener {
            .target=[](void*,wl_data_source*,const char*) {},
            .send=[](void* ptr,wl_data_source*,const char* name,int fd) {
                auto& self=*static_cast<FocusTransfer*>(ptr);
                self.d.send(name,self.held,fd,true);
            },
            .cancelled=[](void* ptr,wl_data_source* gone) {
                auto& self=*static_cast<FocusTransfer*>(ptr);
                wl_data_source_destroy(gone);
                if (self.source!=gone) return;
                self.source=nullptr;
                self.d.cancelled();
            },
            .dnd_drop_performed=[](void*,wl_data_source*) {},
            .dnd_finished=[](void*,wl_data_source*) {},
            .action=[](void*,wl_data_source*,uint32_t) {}};
        source=wl_data_device_manager_create_data_source(manager);
        held=std::move(content);
        wl_data_source_add_listener(source,&listener,this);
        for (const auto& type : order.isEmpty() ? held.keys() : order) wl_data_source_offer(source,type.constData());
        wl_data_device_set_selection(data,source,serial);
        wl_display_roundtrip(d.display);
        withdraw();
        wl_display_flush(d.display);
    }

private:
    void listen()
    {
        static const wl_data_offer_listener names {
            .offer=[](void* ptr,wl_data_offer* offer,const char* name) {
                auto& list=static_cast<FocusTransfer*>(ptr)->formats[offer];
                if (list.size()<=512) list.append(name);
            },
            .source_actions=[](void*,wl_data_offer*,uint32_t) {},
            .action=[](void*,wl_data_offer*,uint32_t) {}};
        static const wl_data_device_listener selections {
            .data_offer=[](void* ptr,wl_data_device*,wl_data_offer* offer) {
                static_cast<FocusTransfer*>(ptr)->formats.insert(offer,{});
                wl_data_offer_add_listener(offer,&names,ptr);
            },
            .enter=[](void*,wl_data_device*,uint32_t,wl_surface*,wl_fixed_t,wl_fixed_t,wl_data_offer*) {},
            .leave=[](void*,wl_data_device*) {},
            .motion=[](void*,wl_data_device*,uint32_t,wl_fixed_t,wl_fixed_t) {},
            .drop=[](void*,wl_data_device*) {},
            .selection=[](void* ptr,wl_data_device*,wl_data_offer* offer) {
                auto& self=*static_cast<FocusTransfer*>(ptr);
                if (self.current && self.formats.remove(self.current)) wl_data_offer_destroy(self.current);
                self.current=offer;
                self.types=self.formats.value(offer);
            }};
        static const wl_keyboard_listener keys {
            .keymap=[](void*,wl_keyboard*,uint32_t,int fd,uint32_t) { ::close(fd); },
            .enter=[](void* ptr,wl_keyboard*,uint32_t serial,wl_surface*,wl_array*) {
                static_cast<FocusTransfer*>(ptr)->serial=serial;
            },
            .leave=[](void*,wl_keyboard*,uint32_t,wl_surface*) {},
            .key=[](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t) {},
            .modifiers=[](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t) {},
            .repeat_info=[](void*,wl_keyboard*,int32_t,int32_t) {}};
        static const xdg_wm_base_listener alive {
            .ping=[](void*,xdg_wm_base* base,uint32_t serial) { xdg_wm_base_pong(base,serial); }};
        xdg_wm_base_add_listener(shell,&alive,this);
        data=wl_data_device_manager_get_data_device(manager,d.seat);
        wl_data_device_add_listener(data,&selections,this);
        keyboard=wl_seat_get_keyboard(d.seat);
        wl_keyboard_add_listener(keyboard,&keys,this);
    }
    void show()
    {
        static const xdg_surface_listener ready {
            .configure=[](void* ptr,xdg_surface* role,uint32_t serial) {
                auto& self=*static_cast<FocusTransfer*>(ptr);
                xdg_surface_ack_configure(role,serial);
                self.draw();
            }};
        static const xdg_toplevel_listener size {
            .configure=[](void*,xdg_toplevel*,int32_t,int32_t,wl_array*) {},
            .close=[](void*,xdg_toplevel*) {},
            .configure_bounds=[](void*,xdg_toplevel*,int32_t,int32_t) {},
            .wm_capabilities=[](void*,xdg_toplevel*,wl_array*) {}};
        surface=wl_compositor_create_surface(compositor);
        role=xdg_wm_base_get_xdg_surface(shell,surface);
        xdg_surface_add_listener(role,&ready,this);
        window=xdg_surface_get_toplevel(role);
        xdg_toplevel_add_listener(window,&size,this);
        xdg_toplevel_set_title(window,"LinuxShun");
        xdg_toplevel_set_app_id(window,"org.linuxshun.capture");
        wl_surface_commit(surface);
    }
    void draw()
    {
        if (!buffer) {
            const int fd=::memfd_create("linuxshun-focus",MFD_CLOEXEC);
            if (fd<0 || ::ftruncate(fd,4)!=0) { if (fd>=0) ::close(fd); return; }
            auto* pool=wl_shm_create_pool(shm,fd,4);
            buffer=wl_shm_pool_create_buffer(pool,0,1,1,4,WL_SHM_FORMAT_ARGB8888);
            wl_shm_pool_destroy(pool);
            ::close(fd);
        }
        wl_surface_attach(surface,buffer,0,0);
        wl_surface_damage(surface,0,0,1,1);
        wl_surface_commit(surface);
    }
    void withdraw()
    {
        if (window) xdg_toplevel_destroy(std::exchange(window,nullptr));
        if (role) xdg_surface_destroy(std::exchange(role,nullptr));
        if (surface) wl_surface_destroy(std::exchange(surface,nullptr));
        if (buffer) wl_buffer_destroy(std::exchange(buffer,nullptr));
    }
    bool wait(int ms)
    {
        while (wl_display_prepare_read(d.display)!=0)
            if (wl_display_dispatch_pending(d.display)<0) return false;
        if (serial) { wl_display_cancel_read(d.display); return true; }
        wl_display_flush(d.display);
        pollfd input{wl_display_get_fd(d.display),POLLIN,0};
        if (::poll(&input,1,ms)<=0) {
            wl_display_cancel_read(d.display);
            return false;
        }
        return wl_display_read_events(d.display)>=0 && wl_display_dispatch_pending(d.display)>=0;
    }

    Device& d;
    wl_registry* registry=nullptr;
    wl_compositor* compositor=nullptr;
    wl_shm* shm=nullptr;
    xdg_wm_base* shell=nullptr;
    wl_data_device_manager* manager=nullptr;
    wl_data_device* data=nullptr;
    wl_keyboard* keyboard=nullptr;
    wl_surface* surface=nullptr;
    xdg_surface* role=nullptr;
    xdg_toplevel* window=nullptr;
    wl_buffer* buffer=nullptr;
    wl_data_source* source=nullptr;
    wl_data_offer* current=nullptr;
    QMap<wl_data_offer*,QList<QByteArray>> formats;
    Formats held;
    uint32_t serial=0;
};
}

std::unique_ptr<Transfer> borrowFocus(Device& device)
{
    auto transfer=std::make_unique<FocusTransfer>(device);
    if (!transfer->take()) return {};
    return transfer;
}
}
