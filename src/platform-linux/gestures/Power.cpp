// 电源动作与熄屏。
#include "RuntimeState.h"
#include "desktop/ShellControls.h"
#include "i18n/NativeWords.h"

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
            auto& shell=ws::desktop::get<ws::desktop::ShellControls>();
            constexpr auto off=ws::desktop::ShellControls::Action::ScreenOff;
            if (const auto support=shell.can(off); !support) return error(support.reason);
            if (!shell.run(off)) error(u"显示器不支持 DPMS 关闭，请检查显示器设置。"_s);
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
        const auto refused=(ws::linuxtexts::native("windows") ? u"电源或锁屏请求被拒绝，请检查登录会话和 KDE 电源管理权限。"_s : u"电源或锁屏请求被拒绝，请检查登录会话和电源管理权限。"_s);
        qInfo()<<GetTickCount64()<<"power request"<<method;
        if (qEnvironmentVariable("LINUXSHUN_NESTED")!=u"1") return;
        auto bus=QDBusConnection::sessionBus();
        auto call=QDBusMessage::createMethodCall(u"org.linuxshun.TestPower"_s,u"/Power"_s,u"org.linuxshun.TestPower"_s,method);
#else
        if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) return;
        const auto refused=(ws::linuxtexts::native("windows") ? u"电源或锁屏请求被拒绝，请检查登录会话和 KDE 电源管理权限。"_s : u"电源或锁屏请求被拒绝，请检查登录会话和电源管理权限。"_s);
        if (logout) {
            if (!ws::desktop::get<ws::desktop::ShellControls>().run(ws::desktop::ShellControls::Action::LogOut))
                actionFailed(method,refused);
            return;
        }
        auto bus=login?QDBusConnection::systemBus():QDBusConnection::sessionBus();
        auto call=login?QDBusMessage::createMethodCall(u"org.freedesktop.login1"_s,u"/org/freedesktop/login1"_s,
                                                     u"org.freedesktop.login1.Manager"_s,method)
                  :QDBusMessage::createMethodCall(u"org.freedesktop.ScreenSaver"_s,u"/ScreenSaver"_s,
                                                u"org.freedesktop.ScreenSaver"_s,u"Lock"_s);
#endif
        if (login) call<<false;
        auto result=bus.call(call,QDBus::Block,1200);
        if (result.type()==QDBusMessage::ErrorMessage)
            actionFailed(method+u" "_s+result.errorName(),refused);
    });
}
}
