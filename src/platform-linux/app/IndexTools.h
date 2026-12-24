#pragma once
#include "Host.h"
#include "Settings.h"
#include "SystemCatalog.h"

namespace ws {
void appendSwitchPlaces(PlaceList&,const QString&,bool);
plugin::ToolBridge indexTools(plugin::Host*,IndexService*,std::function<Settings()>);
}
