// 手势的全局快捷键（紧急停用、电源确认键、按键规则）。
#include "RuntimeState.h"
#include "desktop/Hotkeys.h"
#include "desktop/kde/KGlobalAccelBus.h"
#include "i18n/NativeWords.h"

using namespace Qt::StringLiterals;
using gestures::Builtin;
namespace {
namespace accel=ws::desktop::accel;
const auto component=u"org.linuxshun.gestures"_s;
QMap<QString,QKeySequence> registered;
QMap<QString,QMetaObject::Connection> connections;
ws::desktop::Hotkeys& hotkeys()
{
    return ws::desktop::get<ws::desktop::Hotkeys>();
}
std::optional<accel::Keys> saved(const QString& name)
{
    if (qstrcmp(hotkeys().name(),"kde")) return accel::Keys{};
    return accel::keys(accel::actionId(component,name));
}
}
QString actionName(HWND w,int id)
{
    if (id==rescue) return u"gesture9000"_s;
    if (id==0x4753 || id==0x4754) return u"drawing-cancel-%1"_s.arg(id);
    return w->shortcutGroup+u"-"_s+QString::number(id);
}
void removeKey(const QString& name)
{
    QObject::disconnect(connections.take(name));
    if (!registered.contains(name)) return;
    const auto key=registered.take(name);
    // 用户在 KDE 设置里改过的键位留着。
    if (saved(name)==accel::Keys{key}) hotkeys().unbind(name);
    else accel::detach(component,name);
}
QStringList registeredKeys() { return registered.keys(); }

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
        const auto current=saved(name);
        // 用户给这个动作另设了键时不覆盖。
        bool ok=current && (current->isEmpty() || *current==accel::Keys{seq})
            && hotkeys().bind(name,id==rescue?u"紧急停用鼠标手势"_s:u"鼠标手势 %1"_s.arg(id),seq)==ws::desktop::Hotkeys::Bound::Yes;
        if (ok) {
            registered.insert(name,seq);
            QObject::disconnect(connections.take(name));
            connections.insert(name,QObject::connect(&hotkeys(),&ws::desktop::Hotkeys::activated,jobs,[=](const QString& pressed){
                if (pressed!=name) return;
                desktop::postUi([=]{
                    if (state->hotkeys.value(name)==token && !sharedContext->locked && (!sharedContext->emergency || id==rescue))
                        window->handler(WM_HOTKEY,id,0);
                });
            }));
        }
        desktop::postUi([=]{
            if (state->hotkeys.value(name)!=token) return;
#ifdef GESTURE_FIXTURE
            if (ok) qInfo().noquote()<<GetTickCount64()<<"Shortcut ready"<<name;
#endif
            if (!ok) {
                state->hotkeys.remove(name);
                if (id==rescue) desktop::error((ws::linuxtexts::native("windows") ? u"未接管鼠标。请先在 KDE 快捷键中释放 Ctrl+Alt+Shift+F12。"_s : u"未接管鼠标。请先在系统快捷键设置中释放 Ctrl+Alt+Shift+F12。"_s));
                else if (name.startsWith(u"rule-")) window->handler(WM_KEYCONFLICT,id,0);
                else if (name.startsWith(u"power-")) {
                    desktop::error((ws::linuxtexts::native("windows") ? u"确认键注册失败，电源动作已取消。请检查 KDE 快捷键冲突。"_s : u"确认键注册失败，电源动作已取消。请检查系统快捷键冲突。"_s));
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
