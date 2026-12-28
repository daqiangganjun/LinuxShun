#pragma once
// 手势运行时的内部状态，供 Runtime.cpp、Hotkeys.cpp、Power.cpp 共用。
#include "Input.h"
#include "Mouse.h"
#include "desktop/Select.h"
#include "desktop/ModifierKeys.h"
#include "desktop/Session.h"
#include "../plugins/Desktop.h"
#include "../RemoteInput.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QStyleHints>
#include <QThread>
#include <QPointer>
#include <QUuid>

using namespace desktop;

using namespace Qt::StringLiterals;

inline constexpr int modifiers[]={0,0,0,VK_MENU,VK_CONTROL,VK_SHIFT,VK_LWIN,0xa5};
inline constexpr int rescue=9000;
struct Key {int qt=0; unsigned code=0;};
Key nativeKey(int vk);

class Runtime;
extern Runtime* state;
extern InputContext sharedContext;
extern QThread actions;
extern QObject* jobs;
QString actionName(HWND w,int id);
void removeKey(const QString& name);
QStringList registeredKeys();

class Runtime final : public QObject {
public:
    QObject* input=nullptr;
    std::function<void()> closeBar;
    Notify tell;
    std::function<void()> denied,pointerDenied;
    ws::desktop::WindowList& windows=ws::plugins::windows();
    ws::desktop::ModifierKeys& keyboard=ws::desktop::get<ws::desktop::ModifierKeys>();
    QMap<HWND,QByteArray> handles;
    std::unique_ptr<QObject> activity;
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
        next->initialized=windows.support() && keyboard.support();
        using Info=ws::desktop::WindowInfo;
        handles.clear();
        for (const auto& w:windows.windows()) {
            if (w.id.isEmpty()) continue;
            const auto handle=reinterpret_cast<HWND>(uintptr_t(w.order));
            handles[handle]=w.id;
            const bool here=ws::plugins::here(w);
            const bool minimized=w.flags & Info::Minimized;
            auto id=w.app.toLower();
            bool usable=here && !minimized && !(w.flags & Info::SkipTaskbar) && !id.isEmpty()
                && id!=u"org.kde.plasmashell" && id!=u"plasmashell" && id!=u"org.kde.kscreenlocker" && w.pid;
            next->windows.insert(handle,{w.id,id,DWORD(w.pid),w.frame,bool(w.flags & Info::FullScreen),usable});
            if (here && !minimized) next->stacking.append(handle);
            if ((w.flags & Info::Active) && usable) next->active=handle;
        }
        next->windows.insert(desktop::shellSurface,{{},u"org.kde.plasmashell"_s,1,{},false,true});
        auto previous=sharedContext->view.exchange(next);
        if (previous && previous->active!=next->active) {
#ifdef GESTURE_FIXTURE
            qInfo()<<GetTickCount64()<<"focus"<<quintptr(next->active);
#endif
            desktop::invalidateSelection();desktop::dismissBar();
        }
    }
    // 修饰键到手势用的虚拟键码。
    static int virtualKey(Qt::Key key)
    {
        switch (key) {
        case Qt::Key_Alt: return VK_MENU;
        case Qt::Key_Control: return VK_CONTROL;
        case Qt::Key_Shift: return VK_SHIFT;
        case Qt::Key_Meta: return VK_LWIN;
        case Qt::Key_AltGr: return 0xa5;
        default: return 0;
        }
    }
    Runtime()
    {
        connect(&windows,&ws::desktop::WindowList::changed,this,&Runtime::refresh);
        connect(&windows,&ws::desktop::WindowList::activeChanged,this,&Runtime::refresh);
        connect(&keyboard,&ws::desktop::ModifierKeys::edge,this,[](Qt::Key key,bool down){
            if (const int code=virtualKey(key)) sharedContext->keys[code]=down;
            if (down) desktop::dismissBar();
        });
        const auto held=keyboard.held(); // 启动时已经按着的键
        sharedContext->keys[VK_MENU]=bool(held & Qt::AltModifier);
        sharedContext->keys[VK_CONTROL]=bool(held & Qt::ControlModifier);
        sharedContext->keys[VK_SHIFT]=bool(held & Qt::ShiftModifier);
        sharedContext->keys[VK_LWIN]=bool(held & Qt::MetaModifier);
        refresh();
        pulse.setInterval(70);
        connect(&pulse,&QTimer::timeout,this,[this]{
            sharedContext->guiBeat=GetTickCount64();
            if (sharedContext->view.load()->initialized!=bool(windows.support() && keyboard.support())) refresh();
        });
        connect(qGuiApp,&QGuiApplication::screenAdded,this,&Runtime::refresh);
        connect(qGuiApp,&QGuiApplication::screenRemoved,this,&Runtime::refresh);
        for (auto screen:qGuiApp->screens()) connect(screen,&QScreen::geometryChanged,this,&Runtime::refresh);
        pulse.start();
        shortcuts.shortcutGroup=u"emergency"_s;
        shortcuts.handler=[this](UINT,WPARAM,LPARAM){
            sharedContext->emergency=true;
            emergencyStop(input);
            desktop::haltInput(true);
            tell(L"已紧急停用手势。请在常规页点重新连接以恢复。");
        };
    }
    void bar(bool visible)
    {
        activity.reset();
        if (!visible) return;
        activity=std::make_unique<QObject>();
        // Wayland 不向后台提供键盘内容。只观察空闲/活动边沿，排除指针活动。
        ws::desktop::get<ws::desktop::Session>().watchIdle(activity.get(),0,[owner=activity.get()](bool idle) {
            if (idle) return;
            auto stamp=GetTickCount64();
            QTimer::singleShot(65,owner,[stamp]{
                if (sharedContext->lastPointer.load()+75<stamp) desktop::dismissBar();
            });
        },true);
    }
};
