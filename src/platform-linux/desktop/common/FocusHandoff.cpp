// layer 表面的取焦交接。时序都来自实测，改动前先跑 focus_stress。
#include "FocusHandoff.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QKeyEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtGui/qguiapplication_platform.h>
#include <qpa/qplatformwindow_p.h>
#include <qpa/qwindowsysteminterface.h>
#include <wayland-client.h>
#include <unistd.h>

#include <memory>
#include <vector>

namespace ws::desktop::handoff {
namespace {
using Layer = LayerShellQt::Window;
using Ticket = quint64;
static Ticket current(QQuickWindow* window) { return window->property("revealTicket").toULongLong(); }

static Ticket serial=0;
static FocusHooks hooks;
static void note(const char* name,int value) { if (hooks.note && !QCoreApplication::closingDown()) hooks.note(name,value); }
static void returnFocus() { if (hooks.returnFocus) hooks.returnFocus(); }
static void acquire(QQuickWindow* window, std::function<void(bool)> presented = {});
static void activated(QQuickWindow* window);
static void hidden(QQuickWindow* window);
static void yield(QQuickWindow* window);

// 以合成器为准的键盘归属。窗口刚隐藏又显示时，Qt 会把“没有焦点窗口”排在队里，
// 随后收到的进入通知因为和尚未更新的旧值相同而被略过，焦点就此丢失。
class KeyboardOwner final : public QObject {
    wl_keyboard* keyboard;
    wl_surface* surface=nullptr;
    void check()
    {
        if (!surface || QGuiApplication::focusWindow() || QGuiApplication::applicationState()==Qt::ApplicationSuspended) return;
        for (auto* window : QGuiApplication::topLevelWindows()) {
            auto* native=window->isVisible() ? window->nativeInterface<QNativeInterface::Private::QWaylandWindow>() : nullptr;
            if (!native || native->surface()!=surface) continue;
            note("keyboard-owner-corrected",window->property("layerWindow").toBool());
            return QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window,Qt::ActiveWindowFocusReason);
        }
    }
    void later() { QTimer::singleShot(0,this,[this]{check();}); }
public:
    KeyboardOwner(QObject* parent,wl_seat* seat) : QObject(parent), keyboard(wl_seat_get_keyboard(seat))
    {
        static constexpr wl_keyboard_listener listener {
            [](void*,wl_keyboard*,uint32_t,int fd,uint32_t){::close(fd);},
            [](void* data,wl_keyboard*,uint32_t,wl_surface* entered,wl_array*) {
                auto* self=static_cast<KeyboardOwner*>(data);
                self->surface=entered;
                self->later();
            },
            [](void* data,wl_keyboard*,uint32_t,wl_surface*){static_cast<KeyboardOwner*>(data)->surface=nullptr;},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,int32_t,int32_t){}
        };
        wl_keyboard_add_listener(keyboard,&listener,this);
        connect(qGuiApp,&QGuiApplication::focusWindowChanged,this,[this](QWindow* focus){ if (!focus) later(); });
    }
    ~KeyboardOwner() override
    {
        if (wl_keyboard_get_version(keyboard)>=WL_KEYBOARD_RELEASE_SINCE_VERSION) wl_keyboard_release(keyboard);
        else wl_keyboard_destroy(keyboard);
    }
};
static bool fault(QQuickWindow* window,const char* name)
{
    return window->property("focusFault").toByteArray()==name && hooks.isolated && hooks.isolated();
}

// 没有键盘的窗口照常显示，点一下重新取焦。
// 没取到键盘的窗口在切换到别的程序后收起，走和平时一样的收起流程。
class Waiting final : public QObject {
    QQuickWindow* window;
    wl_callback* settled=nullptr;
    static inline QHash<QQuickWindow*,Waiting*> active;
    explicit Waiting(QQuickWindow* target) : QObject(target), window(target)
    {
        delete active.value(target);
        active.insert(target,this);
        window->installEventFilter(this);
        connect(window,&QWindow::visibleChanged,this,[this](bool on){ if (!on) deleteLater(); });
    }
public:
    ~Waiting() override
    {
        active.remove(window);
        if (settled) wl_callback_destroy(settled);
    }
    static void end(QQuickWindow* target) { delete active.value(target); }
    static bool contains(QQuickWindow* target) { return active.contains(target); }
    // 没取到焦点。绝不占着键盘，换到别的窗口就收起。合成器不肯给焦点时也只会停在这个状态。
    static void lost(QQuickWindow* window)
    {
        auto* self=new Waiting(window);
        // 映射要等首帧画完，KWin 可能在放弃之后才把键盘给过来，那时也要还回去。
        connect(window,&QWindow::activeChanged,self,[window]{ if (window->isActive()) returnFocus(); },Qt::QueuedConnection);
        returnFocus();
        auto* wayland=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland) return;
        // 交还键盘会让原来的窗口重新激活，等这件事完成再开始留意窗口切换。
        self->settled=wl_display_sync(wayland->display());
        static constexpr wl_callback_listener listener{[](void* data,wl_callback*,uint32_t) {
            auto* self=static_cast<Waiting*>(data);
            wl_callback_destroy(std::exchange(self->settled,nullptr));
            if (hooks.watchSwitch) hooks.watchSwitch(self,[window=self->window]{
                if (!window->isVisible()) return;
                if (hooks.dismiss) hooks.dismiss(window);
                else window->hide();
            });
        }};
        wl_callback_add_listener(self->settled,&listener,self);
    }
    // 主动让给自己的另一个窗口。
    static void yielded(QQuickWindow* window) { new Waiting(window); }
    bool eventFilter(QObject*,QEvent* event) override
    {
        if (event->type()==QEvent::MouseButtonPress) QTimer::singleShot(0,window,[target=window]{acquire(target);});
        return false;
    }
};

static void release(QQuickWindow* window,bool failed)
{
    window->setProperty("revealTicket",++serial);
    window->setProperty("receivedFocus",false);
    window->setProperty("composited",false);
    auto* layer=Layer::get(window);
    layer->setKeyboardInteractivity(failed ? Layer::KeyboardInteractivityNone : Layer::KeyboardInteractivityOnDemand);
    auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (native && native->surface()) {
        wl_surface_commit(native->surface());
        wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
    }
    if (failed) {
        window->setProperty("focusFailed",true);
        qWarning("Keyboard handoff failed; released the layer keyboard");
        // 十进制各位依次为：已显露、首帧已提交、首帧已合成、Qt 认为是活动窗口。
        note("keyboard-handoff-failed",1000*window->isExposed()+100*window->property("presented").toBool()
            +10*window->property("firstFrameAck").isValid()+window->isActive());
        Waiting::lost(window);
    }
}
class Handoff final : public QObject {
    QQuickWindow* target;
    struct Key {
        QPointer<QObject> recipient;
        std::unique_ptr<QKeyEvent> event;
    };
    std::vector<Key> pending;
    wl_keyboard* keyboard = nullptr;
    wl_surface* entered = nullptr;
    // 只核对 KWin 给本客户端的焦点，不解析键盘映射或按键。
    void observeFocus()
    {
        auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland || !wayland->seat() || !wayland->keyboard()) return;
        static const wl_keyboard_listener listener {
            [](void*,wl_keyboard*,uint32_t,int fd,uint32_t){::close(fd);},
            [](void* data,wl_keyboard*,uint32_t,wl_surface* surface,wl_array*) {
                auto* self=static_cast<Handoff*>(data);
                self->entered=surface;
                QMetaObject::invokeMethod(self,[self]{
                    if (active==self) activated(self->target);
                },Qt::QueuedConnection);
            },
            [](void* data,wl_keyboard*,uint32_t,wl_surface*){static_cast<Handoff*>(data)->entered=nullptr;},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,int32_t,int32_t){}
        };
        keyboard=wl_seat_get_keyboard(wayland->seat());
        wl_keyboard_add_listener(keyboard,&listener,this);
    }
    bool eventFilter(QObject* receiver, QEvent* event) override
    {
        if (event->type()==QEvent::Show && receiver!=target) {
            auto* other=qobject_cast<QWindow*>(receiver);
            if (other && other->type()==Qt::Window && !other->property("layerWindow").toBool()) yield(target);
            return false;
        }
        if ((event->type()!=QEvent::KeyPress && event->type()!=QEvent::KeyRelease)
            || !target->isVisible() || receiver!=target) return false;
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key()==Qt::Key_Escape) return false;
        if (key->key()>=Qt::Key_Shift && key->key()<=Qt::Key_Alt) return false;
        if (pending.size()>=64) return false;
        pending.push_back({target->activeFocusItem() ? static_cast<QObject*>(target->activeFocusItem()) : receiver, std::unique_ptr<QKeyEvent>(key->clone())});
        return true;
    }
    static inline Handoff* active = nullptr;
public:
    explicit Handoff(QQuickWindow* window) : QObject(window), target(window)
    {
        if (active) active->stop(false);
        window->setProperty("revealTicket",++serial);
        window->setProperty("focusFailed",false);
        Waiting::end(window);
        active = this;
        observeFocus();
        qApp->installEventFilter(this);
        connect(window,&QWindow::visibleChanged,this,[this](bool visible){
            if (!visible) stop(false);
        });
        connect(window,&QQuickWindow::activeFocusItemChanged,this,[window]{
            if (window->property("receivedFocus").toBool()) deliver(window);
        });
        connect(window,&QWindow::activeChanged,this,[window]{activated(window);},Qt::QueuedConnection);
        QTimer::singleShot(1500,this,[this]{
            if (active!=this) return;
            stop(false,true);
        });
    }
    ~Handoff() override
    {
        if (active==this) active=nullptr;
        if (!keyboard) return;
        if (wl_keyboard_get_version(keyboard)>=WL_KEYBOARD_RELEASE_SINCE_VERSION) wl_keyboard_release(keyboard);
        else wl_keyboard_destroy(keyboard);
    }
    static void relinquish(QQuickWindow* window)
    {
        if (active && active->target==window) active->stop(false);
        hidden(window);
        Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        if (auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>(); native && native->surface()) {
            wl_surface_commit(native->surface());
            wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
        }
    }
    static bool pendingFor(QQuickWindow* window) { return active && active->target==window; }
    static void give(QQuickWindow* window) { if (pendingFor(window)) active->stop(false); }
    static void fail(QQuickWindow* window, Ticket ticket)
    {
        if (active && active->target==window && current(window)==ticket) active->stop(false,true);
    }
    static bool reconcile(QQuickWindow* window)
    {
        if (window->property("focusFailed").toBool() || fault(window,"retry") || fault(window,"timeout")) return false;
        if (!active || active->target!=window || !active->keyboard) return true;
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (!native || !active->entered || native->surface()!=active->entered) return false;
        // 同一 wl_surface 快速重映射时，Qt 可能把成对的 leave/enter 合并掉。
        if (qApp->focusWindow()!=window)
            QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window,Qt::ActiveWindowFocusReason);
        return true;
    }
    static void deliver(QQuickWindow* window)
    {
        auto* owner = active;
        if (!owner || owner->target!=window) return;
        QMetaObject::invokeMethod(owner,[owner,window] {
            if (window->isActive() && qApp->focusWindow()==window && window->activeFocusItem()) owner->stop(true);
        }, Qt::QueuedConnection);
    }
    void stop(bool accept,bool failed=false)
    {
        if (active!=this) return;
        active=nullptr;
        qApp->removeEventFilter(this);
        deleteLater();
        if (!accept) release(target,failed);
        for (auto& key : pending) {
            if (!key.recipient) continue;
            auto* receiver = accept && target->isVisible() && qApp->focusWindow()==target
                && (key.recipient==target || key.recipient==target->activeFocusItem()) ? target : key.recipient.data();
            QCoreApplication::sendEvent(receiver,key.event.get());
        }
    }
};

static void hidden(QQuickWindow* window)
{
    window->setProperty("revealTicket", ++serial);
    window->setProperty("firstFrameAck",{});
    window->setProperty("presented",false);
    window->setProperty("composited",false);
    window->setProperty("receivedFocus",false);
}

static void activated(QQuickWindow* window)
{
    if (!window || !window->isVisible() || !window->isExposed() || !window->property("presented").toBool()
        || !window->property("composited").toBool()) return;
    // 让出或放弃之后，迟到的激活不能恢复键盘交互：KWin 会当即把焦点从别的窗口激活回来。
    if (Waiting::contains(window)) return;
    if (!Handoff::reconcile(window) || !window->isActive() || qApp->focusWindow()!=window) return;
    Handoff::deliver(window);
    window->setProperty("receivedFocus",true);
    Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
    if (auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>(); native && native->surface())
        wl_surface_commit(native->surface());
}

// Qt 的 frameSwapped 只代表已提交，复用同一窗口时 active 还可能来自旧表面。
class FrameAck final : public QObject {
    QQuickWindow* window;
    Ticket ticket;
    wl_callback* callback=nullptr;
    int phase=0;

    bool valid() const
    {
        return ticket==current(window) && window->isVisible() && !window->property("receivedFocus").toBool();
    }
    void observe(wl_callback* next)
    {
        if (callback) wl_callback_destroy(callback);
        callback=next;
        static const wl_callback_listener listener{[](void* ptr,wl_callback*,uint32_t) {
            auto* self=static_cast<FrameAck*>(ptr);
            wl_callback_destroy(std::exchange(self->callback,nullptr));
            QMetaObject::invokeMethod(self,[self]{self->complete();},Qt::QueuedConnection);
        }};
        wl_callback_add_listener(callback,&listener,this);
    }
    void complete()
    {
        if (!valid()) return deleteLater();
        // Qt Wayland 在 enter/leave 后异步同步焦点，先让这些事件到达，再核对本次激活。
        if (phase==0) window->setProperty("firstFrameAck",QVariant::fromValue(ticket));
        if (phase++) {
            window->setProperty("composited",true);
            activated(window);
            if (!valid()) return deleteLater();
            if (phase>6) { Handoff::fail(window,ticket); return deleteLater(); }
            auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
            if (!native || !native->surface()) { Handoff::fail(window,ticket); return deleteLater(); }
            auto* layer=Layer::get(window);
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
            wl_surface_commit(native->surface());
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
            wl_surface_commit(native->surface());
            window->requestActivate();
            window->update();
        }
        observe(wl_display_sync(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display()));
    }
public:
    explicit FrameAck(QQuickWindow* target) : QObject(target), window(target), ticket(current(target))
    {
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (!native || !native->surface() || fault(window,"surface")) { Handoff::fail(window,ticket); deleteLater(); return; }
        observe(wl_surface_frame(native->surface()));
        connect(window,&QWindow::visibleChanged,this,[this](bool on){ if (!on) deleteLater(); });
        window->update();
        QTimer::singleShot(160,this,[this] {
            if (phase==0 && callback && valid()) complete();
        });
    }
    ~FrameAck() override { if (callback) wl_callback_destroy(callback); }
};

static void yield(QQuickWindow* window)
{
    if (!window || !Handoff::pendingFor(window)) return;
    Handoff::give(window);
    // 当作已经取过焦点，这样另一个窗口拿到焦点后，未固定的窗口照常收起。
    for (const char* step : {"presented","composited","receivedFocus"}) window->setProperty(step,true);
    // 可点选的窗口在映射时也会被激活，所以完全不接收键盘，点到它时再重新取焦。
    auto* layer=Layer::get(window);
    layer->setActivateOnShow(false);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (native && native->surface()) wl_surface_commit(native->surface());
    Waiting::yielded(window);
}

static Ticket losing(QQuickWindow* window)
{
    return window && window->isVisible() && !window->isActive() && window->property("receivedFocus").toBool()
        ? current(window) : 0;
}

static void acquire(QQuickWindow* window, std::function<void(bool)> presented)
{
    if (!window || !window->property("layerWindow").toBool()) return;
    if (!presented && window->property("receivedFocus").toBool() && window->isActive()) return;
    if (presented || !Handoff::pendingFor(window)) {
        hidden(window);
        new Handoff(window);
        const auto ticket = current(window);
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [window,ticket,presented] {
            if (current(window)!=ticket) {
                // 中途让出了焦点，窗口仍然显示了。
                if (presented && window->isVisible() && window->property("receivedFocus").toBool()) presented(true);
                return;
            }
            if (!window->isVisible()) return;
            if (!window->isExposed() || fault(window,"frame")) { Handoff::fail(window,ticket); return; }
            if (fault(window,"timeout")) return;
            window->setProperty("presented",true);
            new FrameAck(window);
            if (current(window)!=ticket) return;
            if (presented) presented(true);
            activated(window);
            if (!window->isActive()) window->requestActivate();
        }, Qt::ConnectionType(Qt::SingleShotConnection | Qt::QueuedConnection));
    }
    Layer::get(window)->setActivateOnShow(true);
    Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
    if (window->isVisible()) {
        window->requestActivate();
        window->update();
    }
}
}

void setHooks(FocusHooks value) { hooks=std::move(value); }
void watchKeyboard(QObject* parent)
{
    QObject::connect(qGuiApp,&QCoreApplication::aboutToQuit,parent,[]{ hooks.note={}; });
    auto* wayland=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (wayland && wayland->seat() && wayland->keyboard()) new KeyboardOwner(parent,wayland->seat());
}
void take(QQuickWindow* window, std::function<void(bool)> presented) { acquire(window,std::move(presented)); }
void drop(QQuickWindow* window) { Handoff::relinquish(window); }
void windowHidden(QQuickWindow* window) { hidden(window); }
void windowActivated(QQuickWindow* window) { activated(window); }
quint64 windowLosing(QQuickWindow* window) { return losing(window); }
void giveAway(QQuickWindow* window) { yield(window); }
}
