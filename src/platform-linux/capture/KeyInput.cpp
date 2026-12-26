// 录屏时的按键提示：修饰键状态与本程序窗口收到的按键。
#include "RecordingInput.h"
#include "KeyStream.h"
#include "RecordingPointer.h"
#include "Recorder.h"
#include "capture_keys.h"
#include <QApplication>
#include <QKeyEvent>
#include <QInputMethod>
#include <QMouseEvent>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

namespace ws::capture::recording {
class KeyHook::Input : public QObject {
    KeyHook& hook;
    wl_registry* registry=nullptr;
    org_kde_kwin_keystate* keys=nullptr;
    quint8 mods=0;
    void modifier(uint key,uint value)
    {
        constexpr int codes[]{VK_LMENU,VK_LCONTROL,VK_LSHIFT,VK_LWIN,keycaps::kAltGrKey};
        constexpr int bits[]{keycaps::kAlt,keycaps::kCtrl,keycaps::kShift,keycaps::kWin,keycaps::kAltGr};
        if (key<3 || key>7) return;
        const int bit=bits[key-3];
        const bool down=value!=ORG_KDE_KWIN_KEYSTATE_STATE_UNLOCKED;
        if (down==bool(mods&bit)) return;
        if (!hook.m_paused && hook.m_setup.mode!=keycaps::Mode::Off)
            hook.m_setup.output->push({monotonicTime(),quint16(codes[key-3]),mods,down});
        if (down) mods|=bit;
        else mods&=~bit;
    }
    bool eventFilter(QObject* object,QEvent* event) override
    {
        auto* w=qobject_cast<QWindow*>(object);
        if (hook.m_paused || !w || w->property("captureBar").toBool()) return false;
        const auto& setup=hook.m_setup;
        if (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick || event->type()==QEvent::MouseButtonRelease) {
            auto* m=static_cast<QMouseEvent*>(event);
            const int code=m->button()==Qt::LeftButton ? VK_LBUTTON : m->button()==Qt::RightButton ? VK_RBUTTON : VK_MBUTTON;
            setup.output->push({monotonicTime(),quint16(code),mods,event->type()!=QEvent::MouseButtonRelease,false,
                setup.region.contains(physical(w,m->position()))});
        } else if (setup.mode!=keycaps::Mode::Off && (event->type()==QEvent::KeyPress || event->type()==QEvent::KeyRelease)) {
            auto* e=static_cast<QKeyEvent*>(event);
            const int k=e->key();
            if (k==Qt::Key_Alt || k==Qt::Key_Shift || k==Qt::Key_Meta || k==Qt::Key_Control || k==Qt::Key_AltGr) return false;
            if (auto* focus=QGuiApplication::focusObject(); focus && (focus->property("inputMethodHints").toInt() &
                (Qt::ImhHiddenText|Qt::ImhSensitiveData))) return false;
            static const QHash<int,int> special{{Qt::Key_Space,VK_SPACE},{Qt::Key_Return,VK_RETURN},{Qt::Key_Escape,VK_ESCAPE},
                {Qt::Key_Tab,VK_TAB},{Qt::Key_Delete,VK_DELETE},{Qt::Key_Backspace,VK_BACK},{Qt::Key_Left,VK_LEFT},
                {Qt::Key_Up,VK_UP},{Qt::Key_Right,VK_RIGHT},{Qt::Key_Down,VK_DOWN}};
            const int code=k>=Qt::Key_F1 && k<=Qt::Key_F24 ? VK_F1+k-Qt::Key_F1 : special.value(k,k>=32 && k<127 ? k : 0);
            if (!code || !keycaps::passes(setup.mode,code,mods)) return false;
            keycaps::Key key{monotonicTime(),quint16(code),mods,event->type()==QEvent::KeyPress,e->isAutoRepeat()};
            if (setup.mode==keycaps::Mode::All && !(mods&keycaps::kCommandMods))
                for (int i=0;i<std::min<qsizetype>(2,e->text().size());++i) key.text[i]=e->text()[i].unicode();
            setup.output->push(key);
        }
        return false;
    }
public:
    explicit Input(KeyHook& owner) : hook(owner)
    {
        static const org_kde_kwin_keystate_listener state{[](void* data,auto*,uint key,uint val){
            static_cast<Input*>(data)->modifier(key,val);
        }};
        static const wl_registry_listener listener{
            [](void* data,wl_registry* r,uint name,const char* iface,uint v) {
                if (v<5 || strcmp(iface,org_kde_kwin_keystate_interface.name)) return;
                auto* self=static_cast<Input*>(data);
                self->keys=static_cast<org_kde_kwin_keystate*>(wl_registry_bind(r,name,&org_kde_kwin_keystate_interface,5));
                org_kde_kwin_keystate_add_listener(self->keys,&state,self);
                org_kde_kwin_keystate_fetchStates(self->keys);
            }, [](void*,auto*,uint){}
        };
        if (auto* native=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()) {
            registry=wl_display_get_registry(native->display());
            wl_registry_add_listener(registry,&listener,this);
        }
        qApp->installEventFilter(this);
    }
    ~Input() override
    {
        if (keys) org_kde_kwin_keystate_destroy(keys);
        if (registry) wl_registry_destroy(registry);
    }
};
KeyHook::KeyHook(Setup setup) : m_setup(std::move(setup)) { input=std::make_unique<Input>(*this); }
KeyHook::~KeyHook() = default;
void KeyHook::setPaused(bool paused) { m_paused=paused; }
}
