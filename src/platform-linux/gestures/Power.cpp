// 电源动作与熄屏。
#include "RuntimeState.h"

using namespace Qt::StringLiterals;
using gestures::Builtin;
namespace desktop {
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
void powerCall(QString method)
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
}
