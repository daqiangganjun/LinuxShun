#include "AppCatalog.h"
#include "FuzzyMatch.h"
#include "History.h"
#include "Pinyin.h"
#include "PathText.h"
#include <QFileInfo>
#include "Query.h"
#include "SystemCatalog.h"
#include "TextUtil.h"
#include "Wtf8.h"
#include <QCollator>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QStringTokenizer>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
namespace ws {
namespace {
#include "appConstants.inc"
#include "appHelpers.inc"
#include "appWords.inc"
bool isListedProgram(QStringView path)
{
    return path.endsWith(u".desktop") || path.endsWith(u".AppImage") || path.endsWith(u".exe", Qt::CaseInsensitive);
}
const AppInfo* findApp(const AppList& apps, QStringView path)
{
    for (auto& app : apps)
        if (app.launchPath() == path)
            return &app;
    return nullptr;
}
#include "appQuery.inc"
#include "appRank.inc"
}
constexpr QStringView kPathPrefix = u"linuxshun-place:";
#include "placeQuery.inc"
#include "placePredicates.inc"
namespace {
#include "recency.inc"
#include "frequent.inc"
}

namespace ws {
AppInfo programApp(const QString& path)
{
    if (!path.startsWith(u'/') || !isListedProgram(path)) return {};
    AppInfo app;
    app.id = app.target = path;
    app.name = QFileInfo(path).completeBaseName();
    app.kind = AppKind::Desktop;
    app.portable = true;
    app.prepare();
    return app;
}
}

namespace ws {
namespace {
bool inFolder(const QString& path, const QString& folder)
{
    if (path.startsWith(u'/'))
        return path != folder && pathtext::inChosenFolders({folder}, path);
    return !folder.isEmpty() && path.size() > folder.size() && path[folder.size()] == u'\\'
        && path.startsWith(folder, Qt::CaseInsensitive);
}
#include "installedNames.inc"
}

bool ws::sharedInstallFolder(const QString& folder, const QStringList& shared)
{
    if (folder.startsWith(u'/'))
        return folder == u"/" || shared.contains(folder);
    return folder.size() <= 3 || shared.contains(folder, Qt::CaseInsensitive);
}
