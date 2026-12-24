#pragma once
#include <QImage>
#include <QWindow>
namespace ws {
QImage linuxPreviewImage(const QString&,int,QSize* original=nullptr);
bool linuxThumbnailType(const QString&);
QRect linuxLauncherArea(QWindow*);
void placeLinuxPreview(QWindow*,QWindow*,QRect,bool);
}
