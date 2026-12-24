#include "Input.h"
#include "../app/clipboard/GestureTransfer.h"
#include "capture/control.h"
#include <QDeadlineTimer>
#include <QScopeGuard>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QUuid>
#include <sys/socket.h>
#include <QBuffer>
#include <QSocketNotifier>
#include <future>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace desktop {
namespace {
using Offer=ext_data_control_offer_v1;
struct Primary {
    wl_display* display=nullptr;
    wl_registry* registry=nullptr;
    wl_seat* seat=nullptr;
    ext_data_control_manager_v1* manager=nullptr;
    ext_data_control_device_v1* device=nullptr;
    Offer* current=nullptr;
    QMap<Offer*,QList<QByteArray>> offers;
    ext_data_control_source_v1* source=nullptr;
    using Formats=QMap<QByteArray,QByteArray>;
    Formats payload;
    Offer* clipboard=nullptr;
    unsigned changes=0;
    std::function<void()> consumed,cancelled;
    uintptr_t owner=0;
    unsigned revision=0,started=0;
    HWND candidate=nullptr;
    POINT from{};
    uint64_t until=0;
    bool dragged=false;
    void updated()
    {
        ++revision;
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"primary change"<<revision<<bool(current);
#endif
        owner=0;
        dismissBar();
        if (current && dragged && candidate==GetForegroundWindow() && GetTickCount64()<=until) trust();
    }
    void trust()
    {
        if (candidate && candidate==GetForegroundWindow() && current && revision!=started) {
            owner=reinterpret_cast<uintptr_t>(candidate);
            candidate=nullptr;
        }
    }
    Primary()
    {
        auto w=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!w) return;
        display=w->display();
        registry=wl_display_get_registry(display);
        static const wl_registry_listener listener{
            [](void* p,wl_registry* reg,uint32_t id,const char* name,uint32_t){
                auto self=static_cast<Primary*>(p);
                if (!self->seat && !strcmp(name,"wl_seat"))
                    self->seat=static_cast<wl_seat*>(wl_registry_bind(reg,id,&wl_seat_interface,1));
                if (!strcmp(name,"ext_data_control_manager_v1"))
                    self->manager=static_cast<ext_data_control_manager_v1*>(wl_registry_bind(reg,id,&ext_data_control_manager_v1_interface,1));
            },[](void*,wl_registry*,uint32_t){}};
        wl_registry_add_listener(registry,&listener,this);
        if (wl_display_roundtrip(display)<0 || !seat || !manager) return;
        static const ext_data_control_offer_v1_listener names{
            [](void* p,Offer* o,const char* type){
                auto& list=static_cast<Primary*>(p)->offers[o];
                if (list.size()<=512) list.append(type);
            }};
        static const ext_data_control_device_v1_listener events{
            [](void* p,auto*,Offer* o){ext_data_control_offer_v1_add_listener(o,&names,p);},
            [](void* p,auto*,Offer* o){
                auto self=static_cast<Primary*>(p);
                self->drop(std::exchange(self->clipboard,o));
                ++self->changes;
#ifdef GESTURE_FIXTURE
                qInfo()<<GetTickCount64()<<"Clipboard version"<<self->changes;
#endif
            },
            [](void* p,auto*){auto self=static_cast<Primary*>(p);self->drop(std::exchange(self->current,nullptr));},
            [](void* p,auto*,Offer* o){
                auto self=static_cast<Primary*>(p);
                self->drop(std::exchange(self->current,o));
                self->updated();
            }};
        device=ext_data_control_manager_v1_get_data_device(manager,seat);
        ext_data_control_device_v1_add_listener(device,&events,this);
        wl_display_roundtrip(display);
    }
    void drop(Offer* o)
    {
        if (o) {offers.remove(o);ext_data_control_offer_v1_destroy(o);}
    }
    ~Primary()
    {
        for (auto o:offers.keys()) drop(o);
        if (source) ext_data_control_source_v1_destroy(source);
        if (device) ext_data_control_device_v1_destroy(device);
        if (manager) ext_data_control_manager_v1_destroy(manager);
        if (seat) wl_seat_destroy(seat);
        if (registry) wl_registry_destroy(registry);
    }
    QByteArray format() const
    {
        if (!current || !owner || owner!=reinterpret_cast<uintptr_t>(GetForegroundWindow())) return {};
        auto types=offers.value(current);
        if (types.size()>512) return {};
        QByteArray choice;
        for (const auto& t:types) {
            auto s=t.toLower();
            if (s.contains("password") || s.contains("keepass")) return {};
            if (s=="text/plain;charset=utf-8" || s=="text/plain" || s=="utf8_string") choice=t;
        }
        return choice;
    }
};
std::unique_ptr<Primary> primary;
}
void watchSelection(bool on)
{
    if (on && !primary) primary=std::make_unique<Primary>();
    if (!on) primary.reset();
}
void invalidateSelection()
{
    if (!primary) return;
    primary->owner=0;
    primary->candidate=nullptr;
    ++primary->revision;
}
void buttonEvent(HWND target,bool pressed,POINT p)
{
    if (!primary) return;
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"left"<<pressed<<"target/active"<<quintptr(target)<<quintptr(GetForegroundWindow())
           <<"version"<<primary->revision<<"start"<<primary->started;
#endif
    if (pressed) {
        primary->candidate=target==GetForegroundWindow()?target:nullptr;
        primary->from=p;
        primary->started=primary->revision;
        primary->dragged=false;
    } else if (primary->candidate) {
        primary->dragged=target==primary->candidate && (std::abs(p.x-primary->from.x)>=6 || std::abs(p.y-primary->from.y)>=6);
        primary->until=GetTickCount64()+230;
        if (primary->dragged) {primary->owner=0;primary->trust();}
        else primary->candidate=nullptr;
    }
}
unsigned selectionVersion(HWND w)
{
    return primary && w && primary->owner==reinterpret_cast<uintptr_t>(w) && !primary->format().isEmpty()?primary->revision:0;
}
bool hasSelection()
{
#ifdef GESTURE_FIXTURE
    if (primary) qInfo()<<GetTickCount64()<<"selection read"<<primary->owner<<primary->revision;
#endif
    return primary && !primary->format().isEmpty();
}
gestures::Selected selection(HWND window,bool)
{
    struct Read {
        int fd=-1;
        unsigned revision=0;
        ~Read(){if (fd>=0) close(fd);}
    };
    auto read=std::make_shared<Read>();
    auto opened=std::make_shared<std::promise<bool>>();
    auto response=opened->get_future();
    QMetaObject::invokeMethod(qGuiApp,[read,opened,window]{
        int fds[2];
        if (!IsWindow(window) || !hasSelection() || pipe2(fds,O_CLOEXEC)) {opened->set_value(false);return;}
        read->fd=fds[0];
        read->revision=primary->revision;
        ext_data_control_offer_v1_receive(primary->current,primary->format().constData(),fds[1]);
        close(fds[1]);
        wl_display_flush(primary->display);
        opened->set_value(true);
    });
    using namespace std::chrono_literals;
    if (response.wait_for(150ms)!=std::future_status::ready || !response.get()) return {{},false};
    QDeadlineTimer deadline(380);
    QByteArray bytes;
    pollfd p{read->fd,POLLIN,0};
    while (!deadline.hasExpired() && bytes.size()<=16000) {
        if (poll(&p,1,int(deadline.remainingTime()))<=0) break;
        char data[4096];
        auto n=::read(read->fd,data,sizeof(data));
        if (n<0) break;
        if (!n) {
            auto check=std::make_shared<std::promise<bool>>();
            auto valid=check->get_future();
            QMetaObject::invokeMethod(qGuiApp,[check,window,read]{
                check->set_value(IsWindow(window) && hasSelection() && read->revision==primary->revision);
            });
            if (valid.wait_for(100ms)==std::future_status::ready && valid.get())
                return {QString::fromUtf8(bytes).left(4000).trimmed().toStdWString(),true,read->revision};
            break;
        }
        bytes.append(data,n);
    }
    return {{},false};
}
bool publish(const Primary::Formats& formats)
{
    if (!primary || !primary->device) return false;
    if (formats.isEmpty()) {
        ext_data_control_device_v1_set_selection(primary->device,nullptr);
        return wl_display_flush(primary->display)>=0;
    }
    static const ext_data_control_source_v1_listener sends{
        [](void* p,auto* source,const char* type,int fd){
            auto self=static_cast<Primary*>(p);
            if (self->source!=source || !self->payload.contains(type) || fcntl(fd,F_SETFL,O_NONBLOCK)) {close(fd);return;}
            auto* notify=new QSocketNotifier(fd,QSocketNotifier::Write,qGuiApp);
            QObject::connect(notify,&QObject::destroyed,[fd]{close(fd);});
            QTimer::singleShot(1500,notify,&QObject::deleteLater);
            auto finished=QByteArray(type).startsWith("text/plain")?self->consumed:std::function<void()>{};
            QObject::connect(notify,&QSocketNotifier::activated,notify,[fd,notify,data=self->payload.value(type),finished]() mutable {
                auto n=write(fd,data.data(),data.size());
                if (n>0) data.remove(0,n);
                if (data.isEmpty() || (n<0 && errno!=EAGAIN)) {
                    notify->setEnabled(false);
                    notify->deleteLater();
                    if (data.isEmpty() && finished) finished();
                }
            });
        },
        [](void* p,auto* source){
            auto self=static_cast<Primary*>(p);
            if (self->source==source) {
                self->source=nullptr;
                self->payload.clear();
                if (self->cancelled) self->cancelled();
            }
            ext_data_control_source_v1_destroy(source);
        }};
    primary->payload=formats;
    auto source=primary->source=ext_data_control_manager_v1_create_data_source(primary->manager);
    ext_data_control_source_v1_add_listener(source,&sends,primary.get());
    for (const auto& mime:formats.keys()) ext_data_control_source_v1_offer(source,mime.constData());
    ext_data_control_device_v1_set_selection(primary->device,source);
    return wl_display_flush(primary->display)>=0;
}
bool publishCode(const QImage& image)
{
    QByteArray png;
    QBuffer buffer(&png);
    return buffer.open(QIODevice::WriteOnly) && image.save(&buffer,"PNG") && publish({{"image/png",png}});
}
bool publishText(const std::wstring& words)
{
    return publish({{"text/plain;charset=utf-8",QString::fromStdWString(words).toUtf8()}});
}

namespace {
constexpr int maxPaste=1<<20;
bool peer(QLocalSocket* socket,qint64 pid)
{
    if (!socket) return false;
    ucred who{};
    socklen_t n=sizeof who;
    return !getsockopt(socket->socketDescriptor(),SOL_SOCKET,SO_PEERCRED,&who,&n) &&
        who.uid==geteuid() && (!pid || who.pid==pid);
}
QByteArray marker(const QString& token)
{
    return ws::gestureTransfer::temporary+token.toLatin1();
}
bool safeFormats(const QList<QByteArray>& types)
{
    auto count=types.size();
    for (const auto& type:types) if (ws::gestureTransfer::matches(type,ws::gestureTransfer::restored)) --count;
    if (count>64) return false;
    for (auto t:types) {
        t=t.toLower();
        if (t.isEmpty() || t.contains("password") || t.contains("keepass") || t.startsWith(ws::gestureTransfer::temporary))
            return false;
    }
    return true;
}
// 仅在独立的持有进程内读取。所有格式合用一个上限和截止时间。
bool snapshot(Primary::Formats& saved)
{
    if (!primary->device) return false;
    if (!primary->clipboard) return true;
    auto types=primary->offers.value(primary->clipboard);
    if (types.isEmpty() || !safeFormats(types)) return false;
    int remaining=32<<20;
    QDeadlineTimer limit(900);
    for (const auto& type:types) {
        if (saved.contains(type) || ws::gestureTransfer::matches(type,ws::gestureTransfer::restored)) continue;
        int fds[2];
        if (pipe2(fds,O_CLOEXEC)) return false;
        ext_data_control_offer_v1_receive(primary->clipboard,type.constData(),fds[1]);
        close(fds[1]);
        auto closeRead=qScopeGuard([&]{close(fds[0]);});
        if (wl_display_flush(primary->display)<0) return false;
        auto& bytes=saved[type];
        pollfd wait{fds[0],POLLIN,0};
        for (;;) {
            if (limit.hasExpired() || poll(&wait,1,int(limit.remainingTime()))<=0) return false;
            char buffer[16384];
            auto n=read(fds[0],buffer,sizeof buffer);
            if (n<0 || n>remaining) return false;
            if (!n) break;
            bytes.append(buffer,n);
            remaining-=n;
        }
    }
    return true;
}
bool writeTo(QLocalSocket& pipe,const QByteArray& bytes)
{
    if (pipe.write(bytes)!=bytes.size()) return false;
    while (pipe.bytesToWrite()) if (!pipe.waitForBytesWritten(400)) return false;
    return true;
}
bool response(QLocalSocket& pipe,char ch)
{
    return (pipe.bytesAvailable() || pipe.waitForReadyRead(1350)) && pipe.read(1)==QByteArray(1,ch);
}
}
void pasteText(const QString& text,HWND target)
{
    auto bytes=text.toUtf8();
    if (bytes.isEmpty() || bytes.size()>maxPaste)
        return error(u"输入内容为空或超过 1 MiB，请缩短文字。"_s);
    if (!primary || !primary->device || !safeFormats(primary->offers.value(primary->clipboard)))
        return error(u"为保护原剪贴板，已取消输入。请先复制普通文本，再重试。"_s);
    const auto generation=primary->changes,version=epoch();
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"Type into"<<quintptr(target)<<"version"<<generation;
#endif
    runAction([=] {
        const auto token=QUuid::createUuid().toString(QUuid::Id128);
        QLocalServer server;
        server.setSocketOptions(QLocalServer::AbstractNamespaceOption);
        QProcess child;
        child.setProgram(QCoreApplication::applicationFilePath());
        child.setArguments({u"--hold-paste"_s,token});
        child.setStandardInputFile(QProcess::nullDevice());
        child.setStandardOutputFile(QProcess::nullDevice());
        child.setStandardErrorFile(QProcess::nullDevice());
        qint64 pid=0;
        if (!server.listen(token) || !child.startDetached(&pid) || !server.waitForNewConnection(1200))
            return actionFailed(u"clipboard owner"_s,u"临时剪贴板进程启动失败，请检查安装目录和 Wayland 会话。"_s);
        auto channel=server.nextPendingConnection();
        if (!peer(channel,pid) || !response(*channel,'R'))
            return actionFailed(u"clipboard snapshot"_s,u"无法完整保存原剪贴板，已取消输入。请先复制较小的普通文本。"_s);
        auto permit=std::make_shared<std::promise<bool>>();
        auto result=permit->get_future();
        postUi([=]{
            permit->set_value(primary && primary->changes==generation && epoch()==version &&
                target==GetForegroundWindow() && unchanged(target) && canPaste());
        });
        if (result.wait_for(std::chrono::milliseconds(250))!=std::future_status::ready || !result.get())
            return actionFailed(u"paste target"_s,u"窗口或剪贴板有变化，输入已取消。请回到原窗口重试。"_s);
        if (!writeTo(*channel,QByteArray::number(bytes.size())+'\n'+bytes) || !response(*channel,'S'))
            return actionFailed(u"temporary clipboard"_s,u"临时剪贴板未确认，已取消输入。请检查剪贴板管理器。"_s);
        postUi([=]{
            QTimer::singleShot(25,qGuiApp,[=]{
                if (!primary || primary->changes!=generation+1 || epoch()!=version || target!=GetForegroundWindow() ||
                    !unchanged(target) || !primary->offers.value(primary->clipboard).contains(marker(token)))
                    return error(u"原窗口或剪贴板已改变，未发送粘贴键。"_s);
#ifdef GESTURE_FIXTURE
                qInfo()<<GetTickCount64()<<"Sending paste key";
#endif
                send(target,{VK_CONTROL,'V'});
            });
        });
    });
}

// 输入后仍需为原剪贴板按需供数，持有到下一次复制或会话结束。
int holdPaste(const QString& token)
{
    if (token.size()!=32 || QByteArray::fromHex(token.toLatin1()).toHex()!=token.toLatin1()) return 2;
    QLocalSocket channel;
    channel.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
    channel.connectToServer(token);
    if (!channel.waitForConnected(1200) || !peer(&channel,0)) return 3;
    watchSelection(true);
    auto cleanup=qScopeGuard([]{watchSelection(false);});
    const auto before=primary->changes;
    Primary::Formats saved;
    if (!snapshot(saved) || !writeTo(channel,"R")) return 4;
    while (!channel.canReadLine()) if (channel.bytesAvailable()>10 || !channel.waitForReadyRead(900)) return 5;
    int n=channel.readLine(12).trimmed().toInt();
    if (n<=0 || n>maxPaste) return 6;
    while (channel.bytesAvailable()<n) if (!channel.waitForReadyRead(900)) return 7;
    auto text=channel.read(n);
    if (wl_display_roundtrip(primary->display)<0 || primary->changes!=before) return 8;
    auto tag=marker(token);
    QTimer restore;
    restore.setSingleShot(true);
    primary->cancelled=[]{QCoreApplication::quit();};
    primary->consumed=[&]{
        if (restore.isActive() && restore.remainingTime()>320) restore.start(320);
    };
    QObject::connect(&restore,&QTimer::timeout,[&]{
        if (!primary->source || !primary->offers.value(primary->clipboard).contains(tag)) {
            QCoreApplication::quit();
            return;
        }
        primary->consumed={};
        if (!saved.isEmpty()) saved.insert(ws::gestureTransfer::restored+token.toLatin1(),"1");
        if (!publish(saved) || saved.isEmpty()) QCoreApplication::quit();
    });
    if (!publish({{tag,"1"},{"text/plain;charset=utf-8",text},{"text/plain",text},{"x-kde-passwordManagerHint","secret"}}))
        return 9;
    restore.start(1800);
    if (wl_display_roundtrip(primary->display)<0 || !primary->offers.value(primary->clipboard).contains(tag)) return 10;
    writeTo(channel,"S");
    channel.disconnectFromServer();
    return QCoreApplication::exec();
}
}
