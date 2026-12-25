#include "Unsupported.h"
#include "AppCatalog.h"
#include "CommandLaunch.h"
#include "ContentScanner.h"
#include "Crawler.h"
#include "DocExtractor.h"
#include "FileText.h"
#include "IndexService.h"
#include "ScoopInstall.h"
#include "SearchEngine.h"
#include "ShellDisplayName.h"
#include "SystemCatalog.h"
#include "TrayPrograms.h"
#include "Wsl.h"

namespace ws {

commandlaunch::Kind commandlaunch::kindOf(const QString&)
{
    unsupported("commandlaunch::kindOf");
    return Kind::Other;
}

QString commandlaunch::resolveProgram(const QString&, const QString&)
{
    unsupported("commandlaunch::resolveProgram");
    return {};
}

bool commandlaunch::safeForCmd(const QString&)
{
    unsupported("commandlaunch::safeForCmd");
    return false;
}

shellname::Resolver::~Resolver() = default;
shellname::FolderInfoQ shellname::Resolver::resolveFolderInfoQ(const QString&, const QString&)
{
    unsupported("shellname::Resolver::resolveFolderInfoQ");
    return {};
}





auto windowsAppUses() -> std::vector<AppUse>
{
    unsupported("windowsAppUses");
    return {};
}


auto userIsAdministrator() -> bool
{
    unsupported("userIsAdministrator");
    return false;
}

auto splitCommand(const QString &) -> std::pair<QString, QString>
{
    unsupported("splitCommand");
    return {};
}

auto describeCommand(const QString &) -> QString
{
    unsupported("describeCommand");
    return {};
}

auto tray::running(const AppList &, const SearchResults &) -> std::vector<TrayApp>
{
    unsupported("tray::running");
    return {};
}

auto tray::showHiddenWindow(const QStringList &, const QString &) -> bool
{
    unsupported("tray::showHiddenWindow");
    return false;
}

auto wsl::distributions() -> std::vector<Distribution> { return {}; } // Linux 上没有 WSL

auto wsl::executable() -> QString
{
    unsupported("wsl::executable");
    return {};
}

auto wsl::probe(std::wstring_view, bool) -> State
{
    unsupported("wsl::probe");
    return {};
}

auto wsl::cachedState(std::wstring_view) -> State
{
    unsupported("wsl::cachedState");
    return {};
}

auto wsl::startArguments(std::wstring_view, State) -> QStringList
{
    unsupported("wsl::startArguments");
    return {};
}

auto wsl::connectForOpen(std::wstring_view) -> State
{
    unsupported("wsl::connectForOpen");
    return {};
}

auto scoop::stablePath(const QString &) -> QString
{
    unsupported("scoop::stablePath");
    return {};
}

auto scoop::updateCommand(const Install &) -> QString
{
    unsupported("scoop::updateCommand");
    return {};
}

auto commandlaunch::terminalOfApp(const QString &, const QString &) -> QString
{
    unsupported("commandlaunch::terminalOfApp");
    return {};
}

QString shellname::folderIcon(const QString&) { unsupported("shellname::folderIcon"); return {}; }
} // namespace ws
