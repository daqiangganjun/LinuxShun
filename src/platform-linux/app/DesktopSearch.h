#pragma once
#include "AppCatalog.h"
#include "SystemCatalog.h"
namespace ws {
namespace desktop {
QStringList directories();
quint64 stamp(const QStringList&, bool children = false);
AppList applications(const std::stop_token&);
PlaceList settings(const std::stop_token&);
}
bool inhibitDoubleTap(const QString&,bool,bool,bool,const QStringList&);
QString desktopIcon(const QString& id);
void openPluginTarget(const QString&,const QString&,const QString&,std::function<void(bool)>);
bool launchDesktop(const QString& path);
}
