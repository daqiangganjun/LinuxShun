#pragma once
#include "Recording.h"
#include "Clipboard.h"
#include <QQuickWindow>
namespace ws::capture {
class Recorder;
namespace recording {
QPoint physical(QWindow*,QPointF); // 窗口内位置换成画面像素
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
