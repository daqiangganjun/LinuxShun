// 手势的全局快捷键（紧急停用、电源确认键、按键规则）。
#include "RuntimeState.h"

using namespace Qt::StringLiterals;
using gestures::Builtin;
namespace {
const auto component=u"org.linuxshun.gestures"_s;
QMap<QString,QAction*> registered;
}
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
