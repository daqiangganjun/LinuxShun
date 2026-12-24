#include "Control.h"
#include "ExportLease.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QThreadPool>
#include <QUuid>
#include <memory>
#include <sys/stat.h>

using namespace ws::control;
namespace {
struct Owner {
    wl_display* display=nullptr;
    wl_registry* registry=nullptr;
    wl_seat* seat=nullptr;
    uint32_t ext=0,wlr=0,version=1;
    std::unique_ptr<Transfer> transfer;
    QThreadPool pool;
    bool done=false;
    void finished() { done=true; }
    void cancelled() { done=true; }
    void selection() {}
    void lateFormat() {}
    void send(QByteArray bytes,int fd,bool)
    {
        if (bytes.isEmpty() || !pool.tryStart([fd,bytes]{transmit(fd,bytes);})) ::close(fd);
    }
    bool start(const QByteArray& marker,Formats data)
    {
        pool.setMaxThreadCount(6);
        display=wl_display_connect(nullptr);
        if (!display) return false;
        registry=wl_display_get_registry(display);
        static const wl_registry_listener globals {
            [](void* ptr,wl_registry* r,uint32_t id,const char* name,uint32_t v) {
                auto& self=*static_cast<Owner*>(ptr);
                if (!strcmp(name,Ext::interface->name)) self.ext=id;
                if (!strcmp(name,Wlr::interface->name)) {self.wlr=id;self.version=qMin(v,2u);}
                if (!strcmp(name,wl_seat_interface.name) && !self.seat)
                    self.seat=static_cast<wl_seat*>(wl_registry_bind(r,id,&wl_seat_interface,1));
            },[](void*,wl_registry*,uint32_t) {}};
        wl_registry_add_listener(registry,&globals,this);
        if (wl_display_roundtrip(display)<0 || !seat) return false;
        if (ext) transfer=std::make_unique<Control<Ext,Owner>>(this,ext,1);
        else if (wlr) transfer=std::make_unique<Control<Wlr,Owner>>(this,wlr,version);
        if (!transfer || wl_display_roundtrip(display)<0 || !transfer->types.contains(marker)) return false;
        const auto token="application/x-linuxshun-"+QUuid::createUuid().toByteArray(QUuid::Id128);
        data.insert(token,"1");
        transfer->publish(std::move(data));
        return wl_display_roundtrip(display)>=0 && !done && transfer->types.contains(token);
    }
    ~Owner()
    {
        transfer.reset();
        if (seat) wl_seat_destroy(seat);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
};
}
int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    QFile file;
    struct stat st{};
    if (fstat(0,&st) || !S_ISREG(st.st_mode) || st.st_size>512LL*1024*1024 || !file.open(0,QIODevice::ReadOnly)) return 2;
    QByteArray marker;
    Formats data;
    QDataStream in(&file);
    QString folder;
    in >> marker >> data >> folder;
    if (in.status()!=QDataStream::Ok || !marker.startsWith("application/x-linuxshun-") || data.isEmpty()) return 3;
    ::close(0);
    ws::exports::Lease lease;
    if (!folder.isEmpty() && !lease.acquire(folder)) return 6;
    Owner owner;
    if (!owner.start(marker,std::move(data))) return 4;
    if (::write(1,"1",1)!=1) return 5;
    ::close(1);
    while (!owner.done && wl_display_dispatch(owner.display)>=0) wl_display_flush(owner.display);
    return 0;
}
