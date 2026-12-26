#include "Input.h"
#include <mutex>
#include <QRasterWindow>
#include <QMouseEvent>
#include <QSurfaceFormat>
#include "../plugins/Desktop.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QLoggingCategory>
#include <qpa/qplatformwindow_p.h>
#include <QtGui/qguiapplication_platform.h>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "EdgeMark.h"
#include "WindowDecor.h"
using namespace Qt::StringLiterals;

class Layer;
namespace {
// 全程序共用的 1×1 透明缓冲。
wl_buffer* transparent()
{
    static wl_buffer* pixel=[]() -> wl_buffer* {
        auto* app=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!app) return nullptr;
        wl_shm* shm=nullptr;
        auto* queue=wl_display_create_queue(app->display());
        auto* wrapper=static_cast<wl_display*>(wl_proxy_create_wrapper(app->display()));
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper),queue);
        auto* registry=wl_display_get_registry(wrapper);
        wl_proxy_wrapper_destroy(wrapper);
        static constexpr wl_registry_listener found{
            [](void* data,wl_registry* r,uint32_t id,const char* name,uint32_t) {
                if (!std::strcmp(name,wl_shm_interface.name))
                    *static_cast<wl_shm**>(data)=static_cast<wl_shm*>(wl_registry_bind(r,id,&wl_shm_interface,1));
            },[](void*,wl_registry*,uint32_t){}};
        wl_registry_add_listener(registry,&found,&shm);
        wl_display_roundtrip_queue(app->display(),queue);
        wl_buffer* buffer=nullptr;
        const int fd=::memfd_create("transparent",MFD_CLOEXEC);
        if (shm && fd>=0 && !::ftruncate(fd,4)) {
            auto* pool=wl_shm_create_pool(shm,fd,4);
            buffer=wl_shm_pool_create_buffer(pool,0,1,1,4,WL_SHM_FORMAT_ARGB8888);
            wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(buffer),nullptr);
            wl_shm_pool_destroy(pool);
        }
        if (fd>=0) ::close(fd);
        if (shm) wl_shm_destroy(shm);
        wl_registry_destroy(registry);
        wl_event_queue_destroy(queue);
        return buffer;
    }();
    return pixel;
}
QList<Layer*> leaving;
QList<HWND> dimming;
Q_LOGGING_CATEGORY(fadeLog,"linuxshun.gestures.fade",QtWarningMsg)
std::vector<std::function<void()>> waiting;
bool confirming=true;
}
void whenOverlaysGone(std::function<void()> job)
{
    // 正在淡出的标记立即收起，免得进入截图。
    for (auto window:QList(dimming)) window->finishFade();
    if (!leaving.isEmpty()) waiting.push_back(std::move(job));
    else job();
}

class Layer final : public ws::plugins::Layer {
    wl_callback* composed=nullptr;
public:
    HWND owner;
    QPointer<QScreen> output;
    QPicture picture;
    QPoint offset;
    Layer(QScreen* screen,HWND target):ws::plugins::Layer(screen,target->interactive),owner(target),output(screen)
    {
        // KWin 给新映射的普通 layer surface 播放缩放入场动画，整屏的轨迹层会因此偏离指针。
        // 屏幕提示类型不参与这些动画。
        if (!target->interactive)
            ws::desktop::get<ws::desktop::Overlays>().change(this,[](ws::desktop::Role& role){ role.scope=u"on-screen-display"_s; });
        draw=[this](QPainter& painter){painter.drawPicture(offset,picture);};
    }
    ~Layer() override {settle();}
    bool usable() const {return owner && !leaving.contains(this);}
    void settle()
    {
        if (composed) wl_callback_destroy(std::exchange(composed,nullptr));
        if (leaving.removeOne(this) && leaving.isEmpty())
            for (auto& job:std::exchange(waiting,{})) job();
    }
    // 先换成透明内容，合成器画过之后再撤下窗口。直接撤下时 KWin 会对原内容播放关闭动画，
    // 紧接着的截图就会拍到轨迹。直接提交缓冲，不让 Qt 重画整屏，免得拖慢随后出现的工具条。
    void retire()
    {
        auto* native=nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        auto* surface=isExposed() && native ? native->surface() : nullptr;
        auto* clear=confirming && surface ? transparent() : nullptr;
        if (!confirming && !owner) { delete this; return; }
        if (!clear) return leave();
        if (leaving.contains(this)) return;
        leaving.append(this);
        composed=wl_surface_frame(surface);
        static constexpr wl_callback_listener done{[](void* layer,wl_callback*,uint32_t){static_cast<Layer*>(layer)->leave();}};
        wl_callback_add_listener(composed,&done,this);
        wl_surface_attach(surface,clear,0,0);
        wl_surface_damage(surface,0,0,INT_MAX,INT_MAX);
        wl_surface_commit(surface);
        // 屏幕关闭时不会再有回执。
        QTimer::singleShot(1000,this,[this,sent=composed]{
            if (!sent || composed!=sent) return;
            qWarning("The compositor did not confirm that an overlay was cleared");
            leave();
        });
    }
    void leave()
    {
        // 可交互的窗口留着复用。
        if (owner) { hide(); settle(); }
        else deleteLater();
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        auto pt=e->position().toPoint()-offset;
        if (usable() && owner->hovered) owner->hovered({pt.x(),pt.y()});
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button()!=Qt::LeftButton || !usable() || !owner->pressed) return;
        auto pt=e->position().toPoint()-offset;
        owner->pressed({pt.x(),pt.y()});
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button()!=Qt::LeftButton || !usable() || !owner->clicked) return;
        auto pt=e->position().toPoint()-offset;
        owner->clicked({pt.x(),pt.y()});
    }
};
void confirmOverlays(bool on)
{
    confirming=on;
    if (on) return;
    waiting.clear();
    for (auto* layer:QList(leaving)) {
        if (layer->owner) { layer->hide(); layer->settle(); }
        else delete layer;
    }
}
namespace {
std::mutex destinations;
QMap<HWND,std::shared_ptr<int>> messageReceivers;
}
HWND__::HWND__(Callback handler,bool interactive):handler(std::move(handler)),interactive(interactive)
{
    std::lock_guard lock(destinations);
    messageReceivers.insert(this,std::make_shared<int>(0));
}
HWND__::~HWND__()
{
    dimming.removeOne(this);
    fading.reset();
    std::lock_guard lock(destinations);
    messageReceivers.remove(this);
}
void HWND__::hide()
{
    if (interactive) {
        for (auto& layer:layers) if (layer->isVisible()) layer->retire();
        return;
    }
    for (auto& layer:std::exchange(layers,{})) {
        layer->owner=nullptr;
        layer.release()->retire();
    }
}
void HWND__::present(const QImage& image,POINT at,int alpha)
{
    QPicture frame;
    QPainter p(&frame);
    p.setOpacity(alpha/255.);
    const QSize extent=image.deviceIndependentSize().toSize();
    p.drawImage(QRect({},extent),framed ? ws::decor::framed(image,rounded?8:0) : image);
    p.end();
    present(frame,extent,at);
}
void HWND__::present(const QPicture& frame,QSize extent,POINT at)
{
    origin=at;
    size=extent;
    const QRect box(QPoint(at.x,at.y),extent);
    auto screens=QGuiApplication::screens();
    for (auto& layer:layers)
        if (!layer->output || !box.intersects(layer->output->geometry())) layer->hide();
    for (auto screen:screens) {
        const auto bounds=screen->geometry();
        if (!box.intersects(bounds)) continue;
        auto it=std::ranges::find_if(layers,[&](auto& entry){return entry->output==screen;});
        Layer* layer=it!=layers.end()?it->get():layers.emplace_back(std::make_unique<Layer>(screen,this)).get();
        const auto area=interactive?box.intersected(bounds):bounds;
        if (leaving.contains(layer)) { layer->hide(); layer->settle(); }
        layer->picture=frame;
        layer->offset=box.topLeft()-area.topLeft();
        if (!layer->isVisible() || interactive || layer->size()!=area.size()) {
            if (framed) layer->shadowRadius=rounded?8:0;
            layer->place(area);
        } else layer->update();
    }
}
// 每次换目标都用新的动画对象：改已结束动画的端点会立刻吐出旧进度上的值，看起来就是一闪。
void HWND__::ramp(int target,int ms)
{
    fading=std::make_unique<QVariantAnimation>();
    fading->setStartValue(opacity);
    fading->setEndValue(target);
    fading->setDuration(std::max(1,ms));
    QObject::connect(fading.get(),&QVariantAnimation::valueChanged,this,[this](const QVariant& value) {
        opacity=value.toInt();
        qCDebug(fadeLog,"Mark opacity %d",opacity);
        if (!faded.isNull()) present(faded,origin,opacity);
    });
    QObject::connect(fading.get(),&QVariantAnimation::finished,this,[this] {
        // 收尾会销毁动画，不能在它自己的信号里做。
        if (!opacity) QMetaObject::invokeMethod(this,[this]{ if (!opacity && dimming.contains(this)) finishFade(); },Qt::QueuedConnection);
    });
    fading->start();
}
void HWND__::fade(const QImage& image,POINT at,int alpha)
{
    faded=image;
    origin=at;
    const bool leaving=dimming.removeOne(this);
    const bool rising=!leaving && fading && fading->state()==QAbstractAnimation::Running && fading->endValue().toInt()==alpha;
    if (!rising && opacity!=alpha) ramp(alpha,150*std::abs(alpha-opacity)/std::max(1,alpha));
    present(faded,origin,opacity);
}
void HWND__::fadeOut()
{
    if (dimming.contains(this)) return;
    if (!opacity) return finishFade();
    dimming.append(this);
    ramp(0,150*opacity/204);
}
void HWND__::finishFade()
{
    dimming.removeOne(this);
    if (fading) fading->stop();
    opacity=0;
    faded={};
    hide();
}
HMONITOR MonitorFromPoint(POINT pt,int mode)
{
    auto view=desktop::view();
    if (!view || view->screens.isEmpty()) return nullptr;
    for (int i=0;i<view->screens.size();++i)
        if (view->screens[i].contains(int(pt.x),int(pt.y))) return reinterpret_cast<HMONITOR>(intptr_t(i+1));
    return mode?reinterpret_cast<HMONITOR>(1):nullptr;
}
bool GetMonitorInfoW(HMONITOR monitor,MONITORINFO* out)
{
    auto view=desktop::view();
    int i=int(intptr_t(monitor))-1;
    if (!view || i<0 || i>=view->screens.size()) return false;
    auto r=view->screens[i];
    out->rcWork=out->rcMonitor={r.left(),r.top(),r.right()+1,r.bottom()+1};
    return true;
}
UINT_PTR SetTimer(HWND window,UINT_PTR id,UINT ms,void*)
{
    if (auto task=desktop::hookTimer(id,ms)) return *task;
    auto& timer=window->timers[id];
    if (!timer) {
        timer=new QTimer(window);
        QObject::connect(timer,&QTimer::timeout,window,[window,id]{window->handler(WM_TIMER,id,0);});
    }
    timer->start(ms);
    return id;
}
void KillTimer(HWND window,UINT_PTR id)
{
    if (desktop::hookTimer(id,0)) return;
    if (window) if (auto t=window->timers.value(id)) t->stop();
}
namespace gestures {void discardMessage(UINT,LPARAM);}
bool PostMessageW(HWND window,UINT msg,WPARAM w,LPARAM l)
{
    std::weak_ptr<int> receiver;
    {
        std::lock_guard lock(destinations);
        receiver=messageReceivers.value(window);
    }
    if (receiver.expired()) return false;
    struct Pending {
        UINT message; LPARAM data;
        ~Pending(){if (data) gestures::discardMessage(message,data);}
    };
    auto pending=std::make_shared<Pending>();
    pending->message=msg;
    pending->data=l;
    const auto version=desktop::epoch();
    QMetaObject::invokeMethod(qGuiApp,[=]{
        if (receiver.expired() || version!=desktop::epoch()) return;
        window->handler(msg,w,std::exchange(pending->data,0));
    },Qt::QueuedConnection);
    return true;
}
namespace gestures {
EdgeMark::~EdgeMark(){destroy();}
void EdgeMark::hide(){if (m_window) m_window->fadeOut();}
void EdgeMark::destroy(){delete std::exchange(m_window,nullptr);}
void EdgeMark::show(const Rect& r,uint32_t color)
{
    if (!m_window) m_window=new HWND__;
    QImage image(r.right-r.left,r.bottom-r.top,QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor::fromRgb(color)); // 与原版一样只取颜色，不透明度另定
    m_window->fade(image,{r.left,r.top},204); // 原版的不透明度
}
}
