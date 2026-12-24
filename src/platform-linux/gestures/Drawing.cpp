#include "Input.h"
#include <mutex>
#include <QRasterWindow>
#include <QMouseEvent>
#include <QSurfaceFormat>
#include "../plugins/Desktop.h"
#include "EdgeMark.h"
using namespace Qt::StringLiterals;

class Layer final : public ws::plugins::Layer {
public:
    HWND owner;
    QPointer<QScreen> output;
    QPicture picture;
    QPoint offset;
    Layer(QScreen* screen,HWND target):ws::plugins::Layer(screen,target->interactive),owner(target),output(screen)
    {
        draw=[this](QPainter& painter){painter.drawPicture(offset,picture);};
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        auto pt=e->position().toPoint()-offset;
        if (owner->hovered) owner->hovered({pt.x(),pt.y()});
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button()!=Qt::LeftButton || !owner->pressed) return;
        auto pt=e->position().toPoint()-offset;
        owner->pressed({pt.x(),pt.y()});
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button()!=Qt::LeftButton || !owner->clicked) return;
        auto pt=e->position().toPoint()-offset;
        owner->clicked({pt.x(),pt.y()});
    }
};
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
    std::lock_guard lock(destinations);
    messageReceivers.remove(this);
}
void HWND__::hide()
{
    for (auto& layer:layers) layer->hide();
    if (!interactive) layers.clear();
}
void HWND__::present(const QImage& image,POINT at,int alpha)
{
    QPicture frame;
    QPainter p(&frame);
    p.setOpacity(alpha/255.);
    p.drawImage(0,0,image);
    p.end();
    present(frame,image.size(),at);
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
        layer->picture=frame;
        layer->offset=box.topLeft()-area.topLeft();
        if (!layer->isVisible() || interactive || layer->size()!=area.size()) {
            layer->place(area);
        } else layer->update();
    }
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
void EdgeMark::hide(){if (m_window) m_window->hide();}
void EdgeMark::destroy(){delete std::exchange(m_window,nullptr);}
void EdgeMark::show(const Rect& r,uint32_t color)
{
    if (!m_window) m_window=new HWND__;
    QImage image(r.right-r.left,r.bottom-r.top,QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor::fromRgba(color));
    m_window->present(image,{r.left,r.top});
}
}
