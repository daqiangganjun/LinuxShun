#pragma once
#include "AppCatalog.h"
#include "SearchTypes.h"

namespace ws {
void loadDesktopApps(AppCatalog*);
SearchResult desktopResult(const AppInfo&);
std::vector<AppHit> desktopMatches(const AppList&, const NameMatcher&);
QString desktopIcon(const QString& id);
bool launchDesktop(const QString& path);
}
