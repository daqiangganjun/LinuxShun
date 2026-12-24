#pragma once
#include "Recording.h"
#include "Clipboard.h"
#include <QQuickWindow>
namespace ws::capture {
class Recorder;
namespace recording {
void prepareBar(QQuickWindow*);
void positionBar(QQuickWindow*,QScreen*,QPoint);
void clampBar(QQuickWindow*);
QPoint barPosition(QQuickWindow*);
void prepareInk(QQuickWindow*);
void setPassThrough(QQuickWindow*,bool);
void prepareStream(Options&,Recorder*,QQuickWindow*,bool);
bool watchClicks(QObject*,std::shared_ptr<ClickStream>);
void copyClip(QObject*,const QString&,CopyDone);
}
}
