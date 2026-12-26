#include "RecordingInput.h"
#include "RecordingPointer.h"
#include "Recorder.h"
#include "Jobs.h"
#include "Panels.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QStandardPaths>
#include <QtGui/qguiapplication_platform.h>

using namespace Qt::StringLiterals;
namespace ws::capture::recording {
static desktop::Overlays& overlays() { return desktop::get<desktop::Overlays>(); }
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
namespace {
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
    overlays().change(w,[&](desktop::Role& role){
        role.scope=scope;
        role.level=desktop::Role::Overlay;
        role.reserve=-1;
        role.anchors=Qt::TopEdge|Qt::LeftEdge;
    },w->screen());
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
    overlays().change(w,[w](desktop::Role& role){
        role.keys=w->property("recorder").isValid() ? desktop::Role::OnDemand : desktop::Role::None;
    });
}
void clampBar(QQuickWindow* w)
{
    auto pos=overlays().offset(w);
    const QSize screen=w->screen()->size();
    pos.setX(qBound(0,pos.x(),qMax(0,screen.width()-w->width())));
    pos.setY(qBound(0,pos.y(),qMax(0,screen.height()-w->height())));
    overlays().change(w,[pos](desktop::Role& role){ role.offset=pos; });
}
void positionBar(QQuickWindow* w,QScreen* screen,QPoint at)
{
    w->setScreen(screen);
    at-=screen->geometry().topLeft();
    overlays().change(w,[at](desktop::Role& role){ role.offset=at; },screen);
    clampBar(w);
}
QPoint barPosition(QQuickWindow* w)
{
    return w->screen()->geometry().topLeft()+overlays().offset(w);
}
void prepareInk(QQuickWindow* w)
{
    layer(w,u"linuxshun-ink"_s);
    w->setProperty("recordingInk",true);
}
void setPassThrough(QQuickWindow* w,bool pass)
{
    w->setFlag(Qt::WindowTransparentForInput,pass);
    overlays().change(w,[pass](desktop::Role& role){
        role.passThrough=pass;
        role.keys=pass ? desktop::Role::None : desktop::Role::OnDemand;
    });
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
