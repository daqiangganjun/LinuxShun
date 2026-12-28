#include "RuntimeState.h"
#include <linux/input-event-codes.h>

using namespace Qt::StringLiterals;
using gestures::Builtin;
Runtime* state=nullptr;
InputContext sharedContext;
QThread actions;
QObject* jobs=nullptr;

namespace {
using namespace desktop;
constexpr int buttons[]={0,BTN_RIGHT,BTN_MIDDLE,BTN_SIDE,BTN_EXTRA,BTN_LEFT};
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
        for (auto name:registeredKeys()) removeKey(name);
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
        haltInput(false);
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
    haltInput(false);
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
    const auto w=state->handles.value(target);
    if (w.isEmpty() || !state->windows.request(w,ws::desktop::WindowList::Action::Activate)) return;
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
        const auto w=state->windows.window(state->handles.value(target));
        if (!w || !(w->flags & ws::desktop::WindowInfo::Movable)) return error(u"KWin 不允许移动此窗口，请试用普通窗口。"_s);
        auto initial=Move::Queued;
        if (!request->compare_exchange_strong(initial,Move::Submitted)) return;
        state->windows.request(w->id,ws::desktop::WindowList::Action::StartMove);
#ifdef GESTURE_FIXTURE
        qInfo("Window move requested");
#endif
    });
}
void window(HWND root,Builtin action)
{
    if (!state || !state->windows.support()) return error(u"无法连接 KWin 窗口管理接口，请检查插件桌面条目。"_s);
    if (action==Builtin::Desktop) {
        state->windows.showDesktop(!state->windows.showingDesktop());
        return;
    }
    if (action==Builtin::TaskView || action==Builtin::LastWindow) {
        switchWindow(action==Builtin::TaskView?u"Overview"_s:u"Walk Through Windows"_s);
        return;
    }
    const auto w=state->windows.window(state->handles.value(root));
    if (!IsWindow(root) || !w || (w->flags & ws::desktop::WindowInfo::SkipTaskbar))
        return error(u"未命中应用窗口，请在目标窗口内起笔。"_s);
    using Action=ws::desktop::WindowList::Action;
    switch(action) {
    case Builtin::Close: state->windows.request(w->id,Action::Close);break;
    case Builtin::Minimize: state->windows.request(w->id,Action::ToggleMinimize);break;
    case Builtin::Maximize: state->windows.request(w->id,Action::ToggleMaximize);break;
    case Builtin::Topmost: state->windows.request(w->id,Action::ToggleKeepAbove);break;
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
