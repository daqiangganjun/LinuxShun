#pragma once
#include <QImage>
#include <functional>
#include <QWindow>
namespace ws {
QString officePreview(const QString&,const std::function<bool()>&,QString&);
QImage linuxPreviewImage(const QString&,int,QSize* original=nullptr);
bool linuxThumbnailType(const QString&);
QRect linuxLauncherArea(QWindow*);
QRect linuxWorkArea(QScreen*);
void placeLinuxPreview(QWindow*,QWindow*,QRect,bool);
}
