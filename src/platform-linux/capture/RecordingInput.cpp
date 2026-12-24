#include "RecordingInput.h"
#include "KeyStream.h"
#include "RecordingPointer.h"
#include "Recorder.h"
#include "Jobs.h"
#include "Panels.h"
#include "capture_keys.h"
#include <LayerShellQt/Window>
#include <QApplication>
#include <QKeyEvent>
#include <QInputMethod>
#include <QMouseEvent>
#include <QPainter>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QStandardPaths>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::capture::recording {
using Layer = LayerShellQt::Window;
namespace {
QPoint physical(QWindow* window,QPointF at)
{
    for (const auto& out : currentOutputs()) {
        if (window->screen()!=out.screen) continue;
        const auto global=window->mapToGlobal(at.toPoint());
        if (window->property("recordingInk").toBool()) return out.pixels.topLeft()+out.local(at);
        return out.pixels.topLeft()+out.local(global-out.logical.topLeft());
    }
    return {-1,-1};
}
class ClickObserver final : public QObject {
public:
    using QObject::QObject;
    std::shared_ptr<ClickStream> queue;
    bool eventFilter(QObject* object,QEvent* event) override
    {
        auto* w=qobject_cast<QWindow*>(object);
        if (w && !w->property("captureBar").toBool() && queue &&
            (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseButtonDblClick)) {
            auto* m=static_cast<QMouseEvent*>(event);
            queue->push(physical(w,m->position()),m->button()==Qt::RightButton);
        }
        return false;
    }
};
void layer(QQuickWindow* w,const QString& scope)
{
    auto* l=Layer::get(w);
    l->setScope(scope);
    l->setLayer(Layer::LayerOverlay);
    l->setExclusiveZone(-1);
    l->setAnchors(Layer::Anchors(Layer::AnchorTop)|Layer::AnchorLeft);
    l->setScreen(w->screen());
}
}
bool watchClicks(QObject* owner,std::shared_ptr<ClickStream> queue)
{
    static QPointer<ClickObserver> observer;
    delete observer.data();
    if (queue) {
        observer=new ClickObserver(owner);
        observer->queue=std::move(queue);
        qApp->installEventFilter(observer);
    }
    return true;
}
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

class BarMotion final : public QObject {
    QQuickWindow* bar;
    QPoint start;
    bool dragging=false;
public:
    explicit BarMotion(QQuickWindow* w):QObject(w),bar(w) { bar->installEventFilter(this); }
    bool eventFilter(QObject*,QEvent* e) override
    {
        if (e->type()==QEvent::MouseButtonRelease || e->type()==QEvent::Hide || e->type()==QEvent::UngrabMouse)
            dragging=false;
        if (e->type()==QEvent::MouseButtonPress) {
            const auto* press=static_cast<QMouseEvent*>(e);
            start=press->position().toPoint();
            dragging=press->button()==Qt::LeftButton && start.x()<28 && start.y()<45;
        }
        if (e->type()==QEvent::MouseMove) {
            const auto* move=static_cast<QMouseEvent*>(e);
            if (move->buttons() & Qt::LeftButton) {
                auto* handler=bar->findChild<QObject*>(u"recordingPanelDrag"_s);
                if (dragging || (handler && handler->property("active").toBool()))
                    positionBar(bar,bar->screen(),barPosition(bar)+move->position().toPoint()-start);
            }
        }
        return false;
    }
};

void prepareBar(QQuickWindow* w)
{
    new BarMotion(w);
    layer(w,u"linuxshun-bar"_s);
    w->setProperty("captureBar",true);
    Layer::get(w)->setKeyboardInteractivity(w->property("recorder").isValid() ?
        Layer::KeyboardInteractivityOnDemand : Layer::KeyboardInteractivityNone);
}
void clampBar(QQuickWindow* w)
{
    auto* l=Layer::get(w);
    auto pos=l->margins();
    const QSize screen=w->screen()->size();
    pos.setLeft(qBound(0,pos.left(),qMax(0,screen.width()-w->width())));
    pos.setTop(qBound(0,pos.top(),qMax(0,screen.height()-w->height())));
    l->setMargins(pos);
}
void positionBar(QQuickWindow* w,QScreen* screen,QPoint at)
{
    w->setScreen(screen);
    auto* l=Layer::get(w);
    l->setScreen(screen);
    at-=screen->geometry().topLeft();
    l->setMargins({at.x(),at.y(),0,0});
    clampBar(w);
}
QPoint barPosition(QQuickWindow* w)
{
    const auto margins=Layer::get(w)->margins();
    return w->screen()->geometry().topLeft()+QPoint(margins.left(),margins.top());
}
void prepareInk(QQuickWindow* w)
{
    layer(w,u"linuxshun-ink"_s);
    w->setProperty("recordingInk",true);
}
void setPassThrough(QQuickWindow* w,bool pass)
{
    w->setFlag(Qt::WindowTransparentForInput,pass);
    Layer::get(w)->setKeyboardInteractivity(pass ? Layer::KeyboardInteractivityNone : Layer::KeyboardInteractivityOnDemand);
    if (w->isVisible()) w->update();
}

void prepareStream(Options& o,Recorder* recorder,QQuickWindow*,bool full)
{
    const auto out=nearest(currentOutputs(),o.region.center());
    auto logical=[&](QPoint pixel) {
        pixel-=out.pixels.topLeft();
        return out.logical.topLeft()+QPoint(qRound(pixel.x()*double(out.logical.width())/out.pixels.width()),
            qRound(pixel.y()*double(out.logical.height())/out.pixels.height()));
    };
    o.logicalRegion=QRect(logical(o.region.topLeft()),logical(o.region.bottomRight()+QPoint(1,1))-QPoint(1,1));
    if (!full) o.windowId=recorder->selectedWindow;
    auto dir=std::make_shared<QTemporaryDir>(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)+u"/ink-XXXXXX"_s);
    if (!dir->isValid()) {
        qWarning("Cannot allocate presenter recording folder");
        return;
    }
    o.overlayFile=dir->filePath(u"frame.png"_s);
    auto* timer=new QTimer(recorder);
    QObject::connect(timer,&QTimer::timeout,recorder,[dir,recorder,timer,out,path=o.overlayFile,region=o.region] {
        if (!recorder->running()) { timer->stop(); timer->deleteLater(); return; }
        for (auto* w:QGuiApplication::allWindows()) {
            if (!w->isVisible() || !w->property("recordingInk").toBool() || w->screen()!=out.screen) continue;
            auto frame=static_cast<QQuickWindow*>(w)->grabWindow();
            if (frame.isNull()) continue;
            frame.setDevicePixelRatio(1);
            QSaveFile file(path);
            if (file.open(QIODevice::WriteOnly) && frame.copy(region.translated(-out.pixels.topLeft())).save(&file,"PNG",10))
                file.commit();
            return;
        }
        if (QFileInfo::exists(path)) QFile::remove(path);
    });
    timer->start(50);
}
void copyClip(QObject* owner,const QString& path,CopyDone done)
{
    dispatch(owner,[path]{return offerFile(path);},std::move(done));
}
}
