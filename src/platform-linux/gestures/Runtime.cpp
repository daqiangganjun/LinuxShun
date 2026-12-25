#include "Input.h"
#include "Mouse.h"
#include "gestures/gesture_keys.h"
#include "gestures/idle.h"
#include "gestures/dpms.h"
#include "../plugins/Desktop.h"
#include "../RemoteInput.h"
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KGlobalAccel>
#include <QAction>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QStyleHints>
#include <QThread>
#include <QPointer>
#include <QUuid>
#include <linux/input-event-codes.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
using namespace KWayland::Client;
using gestures::Builtin;
namespace {
using namespace desktop;
constexpr int buttons[]={0,BTN_RIGHT,BTN_MIDDLE,BTN_SIDE,BTN_EXTRA,BTN_LEFT};
constexpr int modifiers[]={0,0,0,VK_MENU,VK_CONTROL,VK_SHIFT,VK_LWIN,0xa5};
constexpr int rescue=9000;
const auto component=u"org.linuxshun.gestures"_s;
class Runtime;
Runtime* state=nullptr;
InputContext sharedContext;
QThread actions;
QObject* jobs=nullptr;
QMap<QString,QAction*> registered;

class Runtime final : public QObject {
public:
    QObject* input=nullptr;
    std::function<void()> closeBar;
    Notify tell;
    std::function<void()> denied,pointerDenied;
    QPointer<PlasmaWindowManagement> windows;
    QMap<HWND,QPointer<PlasmaWindow>> handles;
    QMap<QByteArray,HWND> ids;
    uintptr_t nextId=0;
    wl_registry* registry=nullptr;
    org_kde_kwin_keystate* keyboard=nullptr;
    ext_idle_notifier_v1* idle=nullptr;
    ext_idle_notification_v1* events=nullptr;
    wl_seat* seat=nullptr;
    org_kde_kwin_dpms_manager* dpms=nullptr;
    QMap<uint32_t,wl_output*> outputs;
    QTimer pulse;
    HWND__ shortcuts;
    QString chosen;
    bool stopping=false,keysOn=false,pointerOn=false,configured=false,pointerBusy=false;
    QMap<QString,unsigned> hotkeys;
    unsigned shortcutId=0;
    void refresh()
    {
        auto next=std::make_shared<View>();
        next->doubleDistance=qGuiApp->styleHints()->mouseDoubleClickDistance();
        next->doubleTime=qGuiApp->styleHints()->mouseDoubleClickInterval();
        for (auto s:qGuiApp->screens()) next->screens<<s->geometry();
        next->initialized=windows && keyboard;
        if (windows) {
            const auto active=windows->activeWindow();
            auto& desktop=ws::plugins::desktop();
            for (auto w:desktop.windows()) {
                if (!w->isValid() || w->uuid().isEmpty()) continue;
                auto& handle=ids[w->uuid()];
                if (!handle) handle=reinterpret_cast<HWND>(++nextId);
                handles[handle]=w;
                const bool here=desktop.here(w);
                auto id=w->appId().toLower();
                bool usable=here && !w->isMinimized() && !w->skipTaskbar() && !id.isEmpty()
                    && id!=u"org.kde.plasmashell" && id!=u"plasmashell" && id!=u"org.kde.kscreenlocker" && w->pid();
                next->windows.insert(handle,{w->uuid(),id,w->pid(),w->geometry(),w->isFullscreen(),usable});
                if (here && !w->isMinimized()) next->stacking.append(handle);
                if (w==active && w->isActive() && usable) next->active=handle;
            }
            for (auto it=ids.begin();it!=ids.end();) {
                if (next->windows.contains(it.value())) {++it;continue;}
                handles.remove(it.value());
                it=ids.erase(it);
            }
        }
        next->windows.insert(shellSurface,{{},u"org.kde.plasmashell"_s,1,{},false,true});
        auto previous=sharedContext->view.exchange(next);
        if (previous && previous->active!=next->active) {
#ifdef GESTURE_FIXTURE
            qInfo()<<GetTickCount64()<<"focus"<<quintptr(next->active);
#endif
            invalidateSelection();dismissBar();
        }
    }
    Runtime()
    {
        auto* wayland=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (wayland) {
            auto& desktop=ws::plugins::desktop();
            windows=desktop.wm;
            if (windows) {
                connect(windows,&PlasmaWindowManagement::showingDesktopChanged,this,&Runtime::refresh);
                connect(windows,&PlasmaWindowManagement::activeWindowChanged,this,&Runtime::refresh);
                connect(windows,&PlasmaWindowManagement::stackingOrderUuidsChanged,this,&Runtime::refresh);
                auto watch=[this](PlasmaWindow* w){
                    connect(w,&PlasmaWindow::fullscreenChanged,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::minimizedChanged,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::geometryChanged,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::appIdChanged,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::skipTaskbarChanged,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::plasmaVirtualDesktopEntered,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::plasmaVirtualDesktopLeft,this,&Runtime::refresh);
                    connect(w,&PlasmaWindow::unmapped,this,&Runtime::refresh);
                };
                for (auto w:windows->windows()) watch(w);
                connect(windows,&PlasmaWindowManagement::windowCreated,this,[this,watch](PlasmaWindow* w){
                    watch(w);
                    refresh();
                });
            }
            if (desktop.desktops) {
                auto subscribe=[this]{
                    for (auto entry:ws::plugins::desktop().desktops->desktops()) {
                        connect(entry,&PlasmaVirtualDesktop::activated,this,&Runtime::refresh,Qt::UniqueConnection);
                        connect(entry,&PlasmaVirtualDesktop::deactivated,this,&Runtime::refresh,Qt::UniqueConnection);
                    }
                    refresh();
                };
                connect(desktop.desktops,&PlasmaVirtualDesktopManagement::done,this,subscribe);
                subscribe();
            }
            registry=wl_display_get_registry(wayland->display());
            static const wl_registry_listener globals{
                [](void* p,wl_registry* reg,uint32_t id,const char* iface,uint32_t version){
                    auto self=static_cast<Runtime*>(p);
                    if (!strcmp(iface,"wl_output")) self->outputs[id]=static_cast<wl_output*>(wl_registry_bind(reg,id,&wl_output_interface,1));
                    if (!strcmp(iface,"wl_seat") && !self->seat) self->seat=static_cast<wl_seat*>(wl_registry_bind(reg,id,&wl_seat_interface,1));
                    if (!strcmp(iface,"ext_idle_notifier_v1")) self->idle=static_cast<ext_idle_notifier_v1*>(
                        wl_registry_bind(reg,id,&ext_idle_notifier_v1_interface,std::min(2u,version)));
                    if (!strcmp(iface,"org_kde_kwin_dpms_manager")) self->dpms=static_cast<org_kde_kwin_dpms_manager*>(
                        wl_registry_bind(reg,id,&org_kde_kwin_dpms_manager_interface,1));
                    if (strcmp(iface,org_kde_kwin_keystate_interface.name) || version<5) return;
                    self->keyboard=static_cast<org_kde_kwin_keystate*>(wl_registry_bind(reg,id,&org_kde_kwin_keystate_interface,5));
                    static const org_kde_kwin_keystate_listener states{
                        [](void*,org_kde_kwin_keystate*,uint32_t code,uint32_t value){
                            if (code<3 || code>=8) return;
                            const bool down=value==ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED;
                            sharedContext->keys[modifiers[code]]=down;
                            if (down) dismissBar();
                        }};
                    org_kde_kwin_keystate_add_listener(self->keyboard,&states,p);
                    org_kde_kwin_keystate_fetchStates(self->keyboard);
                },[](void* p,wl_registry*,uint32_t id){
                    auto& outputs=static_cast<Runtime*>(p)->outputs;
                    if (auto output=outputs.take(id)) wl_output_destroy(output);
                }};
            wl_registry_add_listener(registry,&globals,this);
        }
        refresh();
        pulse.setInterval(70);
        connect(&pulse,&QTimer::timeout,this,[this]{
            sharedContext->guiBeat=GetTickCount64();
            if (sharedContext->view.load()->initialized!=bool(windows && keyboard)) refresh();
        });
        connect(qGuiApp,&QGuiApplication::screenAdded,this,&Runtime::refresh);
        connect(qGuiApp,&QGuiApplication::screenRemoved,this,&Runtime::refresh);
        for (auto screen:qGuiApp->screens()) connect(screen,&QScreen::geometryChanged,this,&Runtime::refresh);
        pulse.start();
        shortcuts.shortcutGroup=u"emergency"_s;
        shortcuts.handler=[this](UINT,WPARAM,LPARAM){
            sharedContext->emergency=true;
            emergencyStop(input);
            tell(L"已紧急停用手势。请在常规页点重新连接以恢复。");
        };
    }
    ~Runtime() override
    {
        if (events) ext_idle_notification_v1_destroy(events);
        if (idle) ext_idle_notifier_v1_destroy(idle);
        if (seat) wl_seat_destroy(seat);
        if (keyboard) org_kde_kwin_keystate_destroy(keyboard);
        for (auto output:outputs) wl_output_destroy(output);
        if (dpms) org_kde_kwin_dpms_manager_destroy(dpms);
        if (registry) wl_registry_destroy(registry);
    }
    void bar(bool visible)
    {
        if (events) ext_idle_notification_v1_destroy(std::exchange(events,nullptr));
        if (!visible || !idle || !seat) return;
        // Wayland 不向后台提供键盘内容。只观察空闲/活动边沿，排除指针活动。
        events=ext_idle_notifier_v1_get_version(idle)>=2 ?
            ext_idle_notifier_v1_get_input_idle_notification(idle,0,seat):ext_idle_notifier_v1_get_idle_notification(idle,0,seat);
        static const ext_idle_notification_v1_listener activity{
            [](void*,auto*){},[](void* p,auto* event) {
                auto self=static_cast<Runtime*>(p);
                auto stamp=GetTickCount64();
                QTimer::singleShot(65,self,[self,event,stamp]{
                    if (self->events==event && sharedContext->lastPointer.load()+75<stamp) dismissBar();
                });
            }};
        ext_idle_notification_v1_add_listener(events,&activity,this);
    }
};

QString actionName(HWND w,int id)
{
    if (id==rescue) return u"gesture9000"_s;
    if (id==0x4753 || id==0x4754) return u"drawing-cancel-%1"_s.arg(id);
    return w->shortcutGroup+u"-"_s+QString::number(id);
}
void removeKey(const QString& name)
{
    if (auto action=registered.take(name)) {
        auto service=KGlobalAccel::self();
        if (service->globalShortcut(component,name)==QList<QKeySequence>{action->data().value<QKeySequence>()})
            service->removeAllShortcuts(action);
        action->deleteLater();
    }
}
}
namespace desktop {
std::shared_ptr<const View> view(){return sharedContext?sharedContext->view.load():nullptr;}
unsigned epoch(){return sharedContext?sharedContext->epoch.load():0;}
void postUi(std::function<void()> fn)
{
    auto s=sharedContext;
    QMetaObject::invokeMethod(qGuiApp,[s,fn=std::move(fn)]{
        if (state && !state->stopping && sharedContext==s) fn();
    },Qt::QueuedConnection);
}
void afterOverlay(std::function<void()> request)
{
    if (!state || state->stopping) return;
    whenOverlaysGone([request=std::move(request)]{
        if (state && !state->stopping) request();
    });
}
void runAction(std::function<void()> job)
{
    if (!state || state->stopping) return;
    QMetaObject::invokeMethod(jobs,[job=std::move(job)]{
        try {job();} catch (...) {postUi([]{error(u"执行动作异常，请检查设置并导出诊断日志。"_s);});}
    });
}
void error(const QString& message)
{
    if (state && !state->stopping) state->tell(message.toStdWString());
}
void actionFailed(const QString& stage,const QString& help)
{
    qWarning()<<"Gesture action failed at"<<stage;
    postUi([help]{error(help);});
}
void start(Hooks hooks,std::function<void()> cancel,std::function<void()> closeBar,Notify notify,
           std::function<void()> denied,std::function<void()> pointerDenied)
{
    confirmOverlays(true);
    sharedContext=std::make_shared<Shared>();
    state=new Runtime;
    state->closeBar=closeBar;
    state->tell=notify;
    state->denied=denied;
    state->pointerDenied=pointerDenied;
    jobs=new QObject;
    jobs->moveToThread(&actions);
    QObject::connect(&actions,&QThread::finished,jobs,&QObject::deleteLater);
    actions.start();
    state->input=startInput(sharedContext,std::move(hooks),[notify](const QString& msg){
        postUi([notify,msg]{notify(msg.toStdWString());});
    },[cancel]{postUi([cancel]{invalidateSelection();cancel();});});
    watchSelection(true);
}
void beginStop()
{
    if (!state || state->stopping) return;
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"Shutdown started";
#endif
    state->stopping=true;
    state->pulse.stop();
    stopInput(state->input);
    QMetaObject::invokeMethod(jobs,[]{
        for (auto name:registered.keys()) removeKey(name);
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"Actions closed";
#endif
        actions.quit();
    });
}
void waitActions(){actions.wait();}
void stop()
{
    if (!state) return;
    closeKeyboard();
    watchSelection(false);
    confirmOverlays(false);
    delete std::exchange(state,nullptr);
    jobs=nullptr;
    sharedContext.reset();
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"Runtime closed";
#endif
}
void abortInput(){if (state && !state->stopping) abortOn(state->input);}
void dismissBar(){if (state && state->closeBar) state->closeBar();}
void setBarVisible(bool on){
#ifdef GESTURE_FIXTURE
    qInfo("Word bar %s",on?"shown":"closed");
#endif
    if (state) state->bar(on);
}
int mask(const gestures::Settings& s,bool left,bool wheel,bool suspended)
{
    if (suspended) return 0;
    int m=(left?mouse::buttonMask(BTN_LEFT):0)|(wheel?mouse::edgeWheel:0);
    if (s.altDrag) m|=mouse::buttonMask(BTN_MIDDLE);
    if (anyFor(s.rules,gestures::TriggerKind::Edge) || anyFor(s.rules,gestures::TriggerKind::Corner) || wheel) m|=mouse::edges;
    for (auto button:s.buttons) m|=mouse::buttonMask(buttons[int(button)]);
    return m;
}
void retryMouse()
{
    postUi([] {
        if (state->chosen.isEmpty()) return;
        if (!state->hotkeys.contains(actionName(&state->shortcuts,rescue)))
            RegisterHotKey(&state->shortcuts,rescue,MOD_CONTROL|MOD_SHIFT|MOD_ALT,VK_F12);
        else inputDevice(state->input,state->chosen,true);
    });
}
void configure(std::string id,bool keys,bool pointer)
{
#ifndef GESTURE_FIXTURE
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED") && !(id=="fixture" && nestedDevice())) return;
#endif
    if (!state || state->stopping) return;
    if (!state->configured || state->keysOn!=keys) {
        state->keysOn=keys;
        keyboard(keys,state->tell,state->denied);
    }
    if (!state->configured || state->pointerOn!=pointer) {
        state->pointerOn=pointer;
        keyboardPointer(pointer,state->tell,state->pointerDenied);
    }
    state->configured=true;
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"Settings applied";
#endif
    auto name=QString::fromStdString(id);
    if (name==state->chosen) return;
    if (!state->chosen.isEmpty()) {
        UnregisterHotKey(&state->shortcuts,rescue);
        inputDevice(state->input,{});
    }
    state->chosen=name;
    if (!name.isEmpty()) RegisterHotKey(&state->shortcuts,rescue,MOD_CONTROL|MOD_SHIFT|MOD_ALT,VK_F12);
}
bool fullscreen(HWND w)
{
    auto v=view();
    return v && v->windows.value(w).fullscreen;
}
std::wstring program(HWND w)
{
    if (!IsWindow(w)) return {};
    auto ids=gestures::programList(view()->windows.value(w).app.toStdWString());
    return ids.empty()?std::wstring():ids.front();
}
bool unchanged(HWND w)
{
    return sharedContext && !sharedContext->locked && !sharedContext->emergency && (!w || IsWindow(w));
}
void onActivated(HWND target,std::function<void()> fn)
{
    if (!IsWindow(target)) return error(u"目标窗口已关闭或不可用，请回到目标应用重试。"_s);
    if (target==shellSurface || target==GetForegroundWindow()) return fn();
    auto w=state->handles.value(target);
    if (!w || !w->isValid()) return;
    w->requestActivate();
    auto timer=new QTimer(state);
    auto until=GetTickCount64()+450;
    auto start=GetForegroundWindow();
    const auto version=epoch();
    QObject::connect(timer,&QTimer::timeout,state,[=]{
        if (IsWindow(target) && epoch()==version && target==GetForegroundWindow()) {
            timer->stop();timer->deleteLater();fn();return;
        }
        if (!IsWindow(target) || version!=epoch() || GetTickCount64()>until ||
            (GetForegroundWindow() && GetForegroundWindow()!=start)) {
            timer->stop();timer->deleteLater();
            error(u"KWin 未激活目标窗口。已取消按键，请先切换到该窗口。"_s);
        }
    });
    timer->start(12);
}
void requestMove(HWND target,MoveRequest request)
{
    postUi([target,request] {
        if (!IsWindow(target)) return;
        auto w=state->handles.value(target);
        if (!w || !w->isMovable()) return error(u"KWin 不允许移动此窗口，请试用普通窗口。"_s);
        auto initial=Move::Queued;
        if (!request->compare_exchange_strong(initial,Move::Submitted)) return;
        w->requestMove();
#ifdef GESTURE_FIXTURE
        qInfo("Window move requested");
#endif
    });
}
void window(HWND root,Builtin action)
{
    if (!state || !state->windows) return error(u"无法连接 KWin 窗口管理接口，请检查插件桌面条目。"_s);
    if (action==Builtin::Desktop) {
        state->windows->setShowingDesktop(!state->windows->isShowingDesktop());
        return;
    }
    if (action==Builtin::TaskView || action==Builtin::LastWindow) {
        switchWindow(action==Builtin::TaskView?u"Overview"_s:u"Walk Through Windows"_s);
        return;
    }
    auto w=state->handles.value(root);
    if (!IsWindow(root) || !w || !w->isValid() || w->skipTaskbar())
        return error(u"未命中应用窗口，请在目标窗口内起笔。"_s);
    switch(action) {
    case Builtin::Close: w->requestClose();break;
    case Builtin::Minimize: w->requestToggleMinimized();break;
    case Builtin::Maximize: w->requestToggleMaximized();break;
    case Builtin::Topmost: w->requestToggleKeepAbove();break;
    default: break;
    }
}
}
HWND GetForegroundWindow()
{
    auto v=desktop::view();
    return v && !sharedContext->locked?v->active:nullptr;
}
HWND WindowFromPoint(POINT pt)
{
    auto v=desktop::view();
    if (!v || sharedContext->locked) return nullptr;
    POINT current;
    GetCursorPos(&current);
    const bool underPointer=current.x==pt.x && current.y==pt.y;
    // 桌面和面板不一定在窗口列表里，以 KWin 在指针处看到的为准。
    if (underPointer && sharedContext->hit.load()==desktop::shellSurface) return desktop::shellSurface;
    for (auto w:v->stacking) {
        const auto& info=v->windows.value(w);
        if (!info.rect.contains(pt.x,pt.y)) continue;
        if (!info.usable) return nullptr;
        if (underPointer && sharedContext->hit.load()!=w) return nullptr;
        return w;
    }
    return nullptr;
}
void GetWindowThreadProcessId(HWND w,DWORD* pid){*pid=IsWindow(w)?desktop::view()->windows.value(w).pid:0;}
bool IsWindow(HWND w)
{
    auto v=desktop::view();
    return w && v && !sharedContext->locked && v->windows.value(w).usable;
}
void GetCursorPos(POINT* at)
{
    uint64_t raw=sharedContext->position.load();
    *at={int32_t(raw),int32_t(raw>>32)};
}
int GetAsyncKeyState(int key){return key>=0 && key<256 && sharedContext->keys[key]?0x8000:0;}

namespace {
struct Key {int qt=0; unsigned code=0;};
Key nativeKey(int vk)
{
    static const unsigned letters[]={KEY_A,KEY_B,KEY_C,KEY_D,KEY_E,KEY_F,KEY_G,KEY_H,KEY_I,KEY_J,KEY_K,KEY_L,KEY_M,
        KEY_N,KEY_O,KEY_P,KEY_Q,KEY_R,KEY_S,KEY_T,KEY_U,KEY_V,KEY_W,KEY_X,KEY_Y,KEY_Z};
    static const unsigned functions[]={KEY_F1,KEY_F2,KEY_F3,KEY_F4,KEY_F5,KEY_F6,KEY_F7,KEY_F8,KEY_F9,KEY_F10,KEY_F11,
        KEY_F12,KEY_F13,KEY_F14,KEY_F15,KEY_F16,KEY_F17,KEY_F18,KEY_F19,KEY_F20,KEY_F21,KEY_F22,KEY_F23,KEY_F24};
    if (vk>='A' && vk<='Z') return {vk,letters[vk-'A']};
    if (vk>='0' && vk<='9') return {vk,unsigned(vk=='0'?KEY_0:KEY_1+vk-'1')};
    if (vk>=VK_F1 && vk<=VK_F24) return {int(Qt::Key_F1)+vk-int(VK_F1),functions[vk-VK_F1]};
    static const QMap<int,Key> keys={
        {VK_LWIN,{Qt::Key_Meta,KEY_LEFTMETA}},{VK_SHIFT,{Qt::Key_Shift,KEY_LEFTSHIFT}},
        {VK_MENU,{Qt::Key_Alt,KEY_LEFTALT}},{VK_CONTROL,{Qt::Key_Control,KEY_LEFTCTRL}},
        {VK_TAB,{Qt::Key_Tab,KEY_TAB}},{VK_ESCAPE,{Qt::Key_Escape,KEY_ESC}},{VK_SPACE,{Qt::Key_Space,KEY_SPACE}},
        {VK_HOME,{Qt::Key_Home,KEY_HOME}},{VK_END,{Qt::Key_End,KEY_END}},{VK_INSERT,{Qt::Key_Insert,KEY_INSERT}},
        {VK_DELETE,{Qt::Key_Delete,KEY_DELETE}},{VK_BACK,{Qt::Key_Backspace,KEY_BACKSPACE}},{VK_RETURN,{Qt::Key_Return,KEY_ENTER}},
        {VK_LEFT,{Qt::Key_Left,KEY_LEFT}},{VK_UP,{Qt::Key_Up,KEY_UP}},{VK_RIGHT,{Qt::Key_Right,KEY_RIGHT}},
        {VK_DOWN,{Qt::Key_Down,KEY_DOWN}},{VK_NEXT,{Qt::Key_PageDown,KEY_PAGEDOWN}},{VK_PRIOR,{Qt::Key_PageUp,KEY_PAGEUP}},
        {VK_APPS,{Qt::Key_Menu,KEY_MENU}},{VK_SNAPSHOT,{Qt::Key_Print,KEY_SYSRQ}},
        {VK_BROWSER_BACK,{Qt::Key_Back,KEY_BACK}},{VK_BROWSER_FORWARD,{Qt::Key_Forward,KEY_FORWARD}},
        {VK_VOLUME_UP,{Qt::Key_VolumeUp,KEY_VOLUMEUP}},{VK_VOLUME_DOWN,{Qt::Key_VolumeDown,KEY_VOLUMEDOWN}},
        {VK_VOLUME_MUTE,{Qt::Key_VolumeMute,KEY_MUTE}},{VK_MEDIA_NEXT_TRACK,{Qt::Key_MediaNext,KEY_NEXTSONG}},
        {VK_MEDIA_PREV_TRACK,{Qt::Key_MediaPrevious,KEY_PREVIOUSSONG}},{VK_MEDIA_PLAY_PAUSE,{Qt::Key_MediaTogglePlayPause,KEY_PLAYPAUSE}},
        {VK_OEM_1,{';',KEY_SEMICOLON}},{VK_OEM_2,{'/',KEY_SLASH}},{VK_OEM_3,{'~',KEY_GRAVE}},
        {VK_OEM_4,{'[',KEY_LEFTBRACE}},{VK_OEM_5,{92,KEY_BACKSLASH}},{VK_OEM_6,{']',KEY_RIGHTBRACE}},
        {VK_OEM_7,{39,KEY_APOSTROPHE}},{VK_OEM_COMMA,{',',KEY_COMMA}},{VK_OEM_PERIOD,{'.',KEY_DOT}},
        {VK_OEM_MINUS,{'-',KEY_MINUS}},{VK_OEM_PLUS,{'=',KEY_EQUAL}}};
    return keys.value(vk);
}
}
bool RegisterHotKey(HWND window,int id,UINT mods,UINT key)
{
    if (!state || state->stopping || !window || !nativeKey(key).qt) return false;
    int chord=nativeKey(key).qt;
    if (mods&MOD_CONTROL) chord|=Qt::CTRL;
    if (mods&MOD_ALT) chord|=Qt::ALT;
    if (mods&MOD_SHIFT) chord|=Qt::SHIFT;
    if (mods&MOD_WIN) chord|=Qt::META;
    const QKeySequence seq(chord);
    const auto name=actionName(window,id);
    if (state->hotkeys.contains(name)) return true;
    const auto token=++state->shortcutId;
    state->hotkeys.insert(name,token);
#ifdef GESTURE_FIXTURE
    if (name.startsWith(u"power-")) qInfo()<<GetTickCount64()<<"Register shortcut"<<name;
#endif
    desktop::runAction([window,name,seq,token,id]{
        auto service=KGlobalAccel::self();
        auto saved=service->globalShortcut(component,name);
        bool ok=false;
        if ((saved.isEmpty() && KGlobalAccel::isGlobalShortcutAvailable(seq)) || saved==QList<QKeySequence>{seq}) {
            auto* action=new QAction(jobs);
            action->setProperty("componentName",component);
            action->setProperty("componentDisplayName",u"LinuxShun 鼠标手势"_s);
            action->setObjectName(name);
            action->setText(id==rescue?u"紧急停用鼠标手势"_s:u"鼠标手势 %1"_s.arg(id));
            action->setData(seq);
            QObject::connect(action,&QAction::triggered,jobs,[=]{
                desktop::postUi([=]{
                    if (state->hotkeys.value(name)==token && !sharedContext->locked && (!sharedContext->emergency || id==rescue))
                        window->handler(WM_HOTKEY,id,0);
                });
            });
            ok=service->setShortcut(action,{seq},KGlobalAccel::NoAutoloading) && service->shortcut(action)==QList<QKeySequence>{seq};
            if (ok) registered.insert(name,action);
            else {
                if (saved.isEmpty()) service->removeAllShortcuts(action);
                delete action;
            }
        }
        desktop::postUi([=]{
            if (state->hotkeys.value(name)!=token) return;
#ifdef GESTURE_FIXTURE
            if (ok) qInfo().noquote()<<GetTickCount64()<<"Shortcut ready"<<name;
#endif
            if (!ok) {
                state->hotkeys.remove(name);
                if (id==rescue) desktop::error(u"未接管鼠标。请先在 KDE 快捷键中释放 Ctrl+Alt+Shift+F12。"_s);
                else if (name.startsWith(u"rule-")) window->handler(WM_KEYCONFLICT,id,0);
                else if (name.startsWith(u"power-")) {
                    desktop::error(u"确认键注册失败，电源动作已取消。请检查 KDE 快捷键冲突。"_s);
                    window->handler(WM_HOTKEY,1,0);
                }
            } else if (id==rescue) desktop::inputDevice(state->input,state->chosen);
        });
    });
    return true;
}
void UnregisterHotKey(HWND window,int id)
{
    if (!state || state->stopping || !window) return;
    auto name=actionName(window,id);
    if (state->hotkeys.remove(name)) desktop::runAction([name]{removeKey(name);});
}

namespace desktop {
void send(HWND target,const std::vector<uint16_t>& keys)
{
    if (!IsWindow(target) || keys.empty() || keys.size()>6) return error(u"按键目标已关闭或组合无效，请检查手势设置。"_s);
    if (keys.size()==3 && (keys[2]==VK_LEFT || keys[2]==VK_RIGHT) &&
        ((keys[0]==VK_CONTROL && keys[1]==VK_LWIN) || (keys[1]==VK_CONTROL && keys[0]==VK_LWIN))) {
        return switchWindow(keys[2]==VK_LEFT?u"Switch to Previous Desktop"_s:u"Switch to Next Desktop"_s);
    }
    QList<unsigned> codes;
    for (auto key:keys) {
        auto k=nativeKey(key);
        if (!k.code || codes.contains(k.code)) return error(u"此组合含有无法映射或重复的按键，请重新录制。"_s);
        codes.append(k.code);
    }
    // 从桌面或面板起笔时，不把编辑类按键发给别的窗口；系统级组合和媒体键照常。
    if (target==shellSurface && GetForegroundWindow() && std::ranges::none_of(keys,[](uint16_t key){
            return key==VK_LWIN || (key>=VK_VOLUME_MUTE && key<=VK_MEDIA_PLAY_PAUSE);}))
        return error(u"起笔处是桌面或面板，这组按键没有接收窗口。请在目标窗口内起笔。"_s);
    auto id=view()->windows.value(target).app.section(u'.',-1);
    if (ws::RemoteInput::isTerminal(id) && codes.size()==2 &&
        codes.front()==KEY_LEFTCTRL && (codes.back()==KEY_C || codes.back()==KEY_V)) codes.insert(1,KEY_LEFTSHIFT);
    onActivated(target,[codes] {
        if (!stroke(codes)) error(u"未能发送按键，请在手势设置的常规页开启键盘授权。"_s);
    });
}
void type(HWND target,const std::wstring& words)
{
    if (target==shellSurface && GetForegroundWindow())
        return error(u"起笔处是桌面或面板，没有可输入文字的窗口。请在目标窗口内起笔。"_s);
    onActivated(target,[text=QString::fromStdWString(words),target] {
        if (!canPaste()) return error(u"输入文字需要键盘权限。请在常规页开启手势按键并确认授权。"_s);
        pasteText(text,target);
    });
}
void power(Builtin action)
{
    if (!state || !unchanged(nullptr)) return;
    if (action==Builtin::ScreenOff) {
#ifndef GESTURE_FIXTURE
        if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) return;
#endif
        QTimer::singleShot(500,state,[token=epoch()]{
            if (epoch()!=token || !unchanged(nullptr)) return;
#ifdef GESTURE_FIXTURE
            powerCall(u"ScreenOff"_s);
#else
            if (!state->dpms || state->outputs.isEmpty()) return error(u"KWin 没有提供 DPMS 接口，请检查显示器节能设置。"_s);
            struct Device {bool supported=false;};
            static const org_kde_kwin_dpms_listener listener{
                [](void* p,auto*,uint32_t on){static_cast<Device*>(p)->supported=on;},
                [](void*,auto*,uint32_t){},
                [](void* p,org_kde_kwin_dpms* dpms){
                    std::unique_ptr<Device> device(static_cast<Device*>(p));
                    if (device->supported) org_kde_kwin_dpms_set(dpms,ORG_KDE_KWIN_DPMS_MODE_OFF);
                    else error(u"显示器不支持 DPMS 关闭，请检查显示器设置。"_s);
                    org_kde_kwin_dpms_release(dpms);
                }};
            for (auto output:state->outputs) {
                auto dpms=org_kde_kwin_dpms_manager_get(state->dpms,output);
                org_kde_kwin_dpms_add_listener(dpms,&listener,new Device);
            }
#endif
        });
        return;
    }
    if (action==Builtin::Sleep) powerCall(u"Suspend"_s);
    if (action==Builtin::Shutdown) powerCall(u"PowerOff"_s);
    if (action==Builtin::Restart) powerCall(u"Reboot"_s);
    if (action==Builtin::SignOut) powerCall(u"Logout"_s);
}
void pointerAction(Builtin action,POINT origin,HWND target)
{
    if (!IsWindow(target)) return error(u"原窗口已关闭，未发送鼠标动作。"_s);
    POINT restore{};
    GetCursorPos(&restore);
    int button=0,notches=gestures::wheelNotches(action);
    switch (action) {
    case Builtin::LeftClick:button=BTN_LEFT;break;
    case Builtin::RightClick:button=BTN_RIGHT;break;
    case Builtin::MiddleClick:button=BTN_MIDDLE;break;
    case Builtin::MouseBack:button=BTN_SIDE;break;
    case Builtin::MouseForward:button=BTN_EXTRA;break;
    default:break;
    }
    if (state->pointerBusy) return error(u"上一个鼠标动作尚未完成，请等指针归位后重试。"_s);
    state->pointerBusy=true;
    struct Step {bool returning=false;int tries=0;std::optional<POINT> last;};
    auto step=std::make_shared<Step>();
    auto timer=new QTimer(state);
    auto version=epoch();
    QObject::connect(timer,&QTimer::timeout,state,[=]{
        auto finish=[&](const QString& message={}){
            timer->stop();timer->deleteLater();
            state->pointerBusy=false;
#ifdef GESTURE_FIXTURE
            qInfo()<<GetTickCount64()<<"Pointer finished"<<message.isEmpty();
#endif
            if (!message.isEmpty()) error(message);
        };
        if (version!=epoch() || !unchanged(nullptr)) return finish();
        POINT here{};
        GetCursorPos(&here);
        auto dest=step->returning?restore:origin;
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"Pointer step"<<int(action)<<here.x<<here.y<<dest.x<<dest.y;
#endif
        if (here.x!=dest.x || here.y!=dest.y) {
            if (++step->tries>7) return finish(u"无法定位指针，已停止。请检查屏幕缩放和鼠标动作授权。"_s);
            if (step->last && here.x==step->last->x && here.y==step->last->y) return;
            step->last=here;
            if (!pointerStep(dest.x-here.x,dest.y-here.y)) return finish(u"定位指针需要单独授权，请在常规页开启鼠标动作。"_s);
            return;
        }
        if (step->returning) return finish();
        step->returning=true;
        step->tries=0;
        step->last.reset();
        if (WindowFromPoint(origin)!=target) {
            error(u"起笔处的窗口已改变，取消鼠标动作。"_s);
            return;
        }
        if (!pointerPress(button,true,notches)) {
            error(u"发送鼠标动作失败。请重新打开“允许鼠标动作”并授权。"_s);
            return;
        }
        if (button) {
            timer->stop();
            QTimer::singleShot(30,Qt::PreciseTimer,timer,[button,timer]{
                if (!pointerPress(button,false,0))
                    error(u"鼠标按钮释放失败，请重新连接鼠标动作授权。"_s);
                timer->start();
            });
        }
    });
    timer->setTimerType(Qt::PreciseTimer);
    timer->start(40);
}
}

void desktop::powerCall(QString method)
{
    runAction([method,version=epoch()]{
        if (version!=epoch() || !unchanged(nullptr)) return;
        bool login=method==u"Suspend" || method==u"PowerOff" || method==u"Reboot";
        bool logout=method==u"Logout";
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"power request"<<method;
        if (qEnvironmentVariable("LINUXSHUN_NESTED")!=u"1") return;
        auto bus=QDBusConnection::sessionBus();
        auto call=QDBusMessage::createMethodCall(u"org.linuxshun.TestPower"_s,u"/Power"_s,u"org.linuxshun.TestPower"_s,method);
#else
        if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) return;
        auto bus=login?QDBusConnection::systemBus():QDBusConnection::sessionBus();
        auto call=login?QDBusMessage::createMethodCall(u"org.freedesktop.login1"_s,u"/org/freedesktop/login1"_s,
                                                     u"org.freedesktop.login1.Manager"_s,method)
                  :logout?QDBusMessage::createMethodCall(u"org.kde.Shutdown"_s,u"/Shutdown"_s,u"org.kde.Shutdown"_s,u"logout"_s)
                  :QDBusMessage::createMethodCall(u"org.freedesktop.ScreenSaver"_s,u"/ScreenSaver"_s,
                                                u"org.freedesktop.ScreenSaver"_s,u"Lock"_s);
#endif
        if (login) call<<false;
        auto result=bus.call(call,QDBus::Block,1200);
        if (result.type()==QDBusMessage::ErrorMessage)
            actionFailed(method+u" "_s+result.errorName(),u"电源或锁屏请求被拒绝，请检查登录会话和 KDE 电源管理权限。"_s);
    });
}
