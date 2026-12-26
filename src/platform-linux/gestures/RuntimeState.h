#pragma once
// 手势运行时的内部状态，供 Runtime.cpp、Hotkeys.cpp、Power.cpp 共用。
#include "Input.h"
#include "Mouse.h"
#include "gestures/gesture_keys.h"
#include "desktop/Select.h"
#include "desktop/Session.h"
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
#include <wayland-client.h>


using namespace KWayland::Client;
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
    QPointer<PlasmaWindowManagement> windows;
    QMap<HWND,QPointer<PlasmaWindow>> handles;
    QMap<QByteArray,HWND> ids;
    uintptr_t nextId=0;
    wl_registry* registry=nullptr;
    org_kde_kwin_keystate* keyboard=nullptr;
    std::unique_ptr<QObject> activity;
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
        next->windows.insert(desktop::shellSurface,{{},u"org.kde.plasmashell"_s,1,{},false,true});
        auto previous=sharedContext->view.exchange(next);
        if (previous && previous->active!=next->active) {
#ifdef GESTURE_FIXTURE
            qInfo()<<GetTickCount64()<<"focus"<<quintptr(next->active);
#endif
            desktop::invalidateSelection();desktop::dismissBar();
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
                    if (!strcmp(iface,"org_kde_kwin_dpms_manager")) self->dpms=static_cast<org_kde_kwin_dpms_manager*>(
                        wl_registry_bind(reg,id,&org_kde_kwin_dpms_manager_interface,1));
                    if (strcmp(iface,org_kde_kwin_keystate_interface.name) || version<5) return;
                    self->keyboard=static_cast<org_kde_kwin_keystate*>(wl_registry_bind(reg,id,&org_kde_kwin_keystate_interface,5));
                    static const org_kde_kwin_keystate_listener states{
                        [](void*,org_kde_kwin_keystate*,uint32_t code,uint32_t value){
                            if (code<3 || code>=8) return;
                            const bool down=value==ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED;
                            sharedContext->keys[modifiers[code]]=down;
                            if (down) desktop::dismissBar();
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
        if (keyboard) org_kde_kwin_keystate_destroy(keyboard);
        for (auto output:outputs) wl_output_destroy(output);
        if (dpms) org_kde_kwin_dpms_manager_destroy(dpms);
        if (registry) wl_registry_destroy(registry);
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
