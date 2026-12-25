// 快捷键录制框（HotkeyRecorder.qml）持有焦点时让 KWin 暂不处理全局快捷键，
// 带 Meta 的组合和已被系统占用的键才能录到，占用者在注册时说明。
// 上游在 Windows 用 ShortcutCapture 做同一件事。编进每个含录制框的进程即生效。
#if __has_include("recorder-inhibit.h")
#include "recorder-inhibit.h"
#else
#include "app/inhibit.h" // 主程序：剪贴板连选已生成
#endif
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtGui/qguiapplication_platform.h>
#include <qpa/qplatformwindow_p.h>
#include <cstring>

namespace {
using Manager=zwp_keyboard_shortcuts_inhibit_manager_v1;
using Inhibitor=zwp_keyboard_shortcuts_inhibitor_v1;

Manager* manager(wl_display* display)
{
    static Manager* found=[display] {
        Manager* bound=nullptr;
        auto* queue=wl_display_create_queue(display);
        auto* wrapper=static_cast<wl_display*>(wl_proxy_create_wrapper(display));
        wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper),queue);
        auto* registry=wl_display_get_registry(wrapper);
        wl_proxy_wrapper_destroy(wrapper);
        static constexpr wl_registry_listener globals{
            [](void* data,wl_registry* r,uint32_t id,const char* name,uint32_t) {
                if (!std::strcmp(name,zwp_keyboard_shortcuts_inhibit_manager_v1_interface.name))
                    *static_cast<Manager**>(data)=static_cast<Manager*>(
                        wl_registry_bind(r,id,&zwp_keyboard_shortcuts_inhibit_manager_v1_interface,1));
            },[](void*,wl_registry*,uint32_t){}};
        wl_registry_add_listener(registry,&globals,&bound);
        wl_display_roundtrip_queue(display,queue);
        if (bound) wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(bound),nullptr);
        wl_registry_destroy(registry);
        wl_event_queue_destroy(queue);
        return bound;
    }();
    return found;
}

bool recorder(const QObject* object)
{
    for (auto* meta=object?object->metaObject():nullptr;meta;meta=meta->superClass())
        if (std::strncmp(meta->className(),"HotkeyRecorder_",15)==0) return true;
    return false;
}

void follow(QObject* focus)
{
    static Inhibitor* hold=nullptr;
    static QPointer<QWindow> held;
    auto* item=qobject_cast<QQuickItem*>(focus);
    // 焦点信号早于 recording 绑定更新，按它的定义判断。
    QWindow* window=item && recorder(item) && !item->property("opensElsewhere").toBool()?item->window():nullptr;
    if (window==held && (hold!=nullptr)==(window!=nullptr)) return;
    auto* app=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (hold) zwp_keyboard_shortcuts_inhibitor_v1_destroy(std::exchange(hold,nullptr));
    held=nullptr;
    if (app && window) {
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (auto* shortcuts=manager(app->display()); shortcuts && native && native->surface() && app->seat()) {
            hold=zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(shortcuts,native->surface(),app->seat());
            held=window;
            QObject::connect(window,&QObject::destroyed,qGuiApp,[]{follow(nullptr);},Qt::SingleShotConnection);
        }
    }
    if (app) wl_display_flush(app->display());
}

void watchRecorders()
{
    if (auto* app=qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        QObject::connect(app,&QGuiApplication::focusObjectChanged,app,&follow);
}
Q_COREAPP_STARTUP_FUNCTION(watchRecorders)
}
