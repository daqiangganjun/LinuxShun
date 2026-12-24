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
#include "ShareIndexer.h"
#include "ShareLister.h"
#include "ShareReach.h"
#include "SystemCatalog.h"
#include "TrayPrograms.h"
#include "WebDav.h"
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

auto findApp(const AppList &, QStringView) -> const AppInfo *
{
    unsupported("findApp");
    return {};
}

auto isListedProgram(QStringView) -> bool
{
    unsupported("isListedProgram");
    return false;
}

auto programApp(const QString &) -> AppInfo
{
    unsupported("programApp");
    return {};
}

auto searchApps(const AppList &, const ParsedQuery &, const NameMatcher &, const QStringList &, const History::Affinities &, FuzzyMode) -> std::vector<AppHit>
{
    unsupported("searchApps");
    return {};
}

auto windowsAppUses() -> std::vector<AppUse>
{
    unsupported("windowsAppUses");
    return {};
}

auto frequentApps(const AppList &, const History &, const std::vector<AppUse> &, qint64, std::size_t, const QStringList &) -> std::vector<std::size_t>
{
    unsupported("frequentApps");
    return {};
}

auto userIsAdministrator() -> bool
{
    unsupported("userIsAdministrator");
    return false;
}

auto isPowerCommand(QStringView) noexcept -> bool
{
    unsupported("isPowerCommand");
    return false;
}

auto powerCommandAction(QStringView) noexcept -> QStringView
{
    unsupported("powerCommandAction");
    return {};
}

auto powerCommandNeedsConfirm(QStringView) noexcept -> bool
{
    unsupported("powerCommandNeedsConfirm");
    return false;
}

auto comesWithSwitches(QStringView) noexcept -> bool
{
    unsupported("comesWithSwitches");
    return false;
}

auto isOwnPlace(const PlaceInfo &) noexcept -> bool
{
    unsupported("isOwnPlace");
    return false;
}

auto isOwnCommand(QStringView) noexcept -> bool
{
    unsupported("isOwnCommand");
    return false;
}

auto windowsPlacesRead(const PlaceList &) noexcept -> bool
{
    unsupported("windowsPlacesRead");
    return false;
}

auto searchPlaces(const PlaceList &, const ParsedQuery &, const NameMatcher &, const QStringList &, const History::Affinities &) -> std::vector<PlaceHit>
{
    unsupported("searchPlaces");
    return {};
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

auto rankedBefore(const SearchResult &, const SearchResult &, RankBy) noexcept -> bool
{
    unsupported("rankedBefore");
    return false;
}

auto appResult(const AppInfo &, bool, int) -> SearchResult
{
    unsupported("appResult");
    return {};
}

auto favoriteResult(const Favorite &, const AppList *, const PlaceList *, QStringView, const FavoriteGroupList *) -> SearchResult
{
    unsupported("favoriteResult");
    return {};
}

auto OwnFolders::holds(std::wstring_view) const -> bool
{
    unsupported("OwnFolders::holds");
    return false;
}

auto hasDirectoryLink(std::wstring_view, std::wstring_view) -> bool
{
    unsupported("hasDirectoryLink");
    return false;
}

auto Crawler::isExcludedDir(std::wstring_view, std::wstring_view) const -> bool
{
    unsupported("Crawler::isExcludedDir");
    return false;
}

auto Crawler::isExcludedPath(std::wstring_view) const -> bool
{
    unsupported("Crawler::isExcludedPath");
    return false;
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

auto share::reach(ReachSteps, std::chrono::milliseconds) -> Reach
{
    unsupported("share::reach");
    return Reach::NoService;
}

auto share::actionSteps(const std::wstring &, std::chrono::milliseconds, ReachProbes) -> ReachSteps
{
    unsupported("share::actionSteps");
    return {};
}

auto share::checkFiles(const std::vector<std::wstring> &, std::chrono::milliseconds, const FileSteps &) -> std::map<std::wstring, Reach>
{
    unsupported("share::checkFiles");
    return {};
}

auto share::classify(unsigned long, bool) noexcept -> Problem
{
    unsupported("share::classify");
    return Problem::Other;
}

auto share::davRefusal(std::wstring_view, Problem, unsigned long) noexcept -> DavRefusal
{
    unsupported("share::davRefusal");
    return {};
}

auto share::probe(std::wstring_view, std::chrono::milliseconds, bool) -> Answer
{
    unsupported("share::probe");
    return {};
}

auto share::reachable(std::wstring_view, std::chrono::milliseconds, bool) -> bool
{
    unsupported("share::reachable");
    return false;
}

auto share::reachablePath(std::wstring_view, bool, std::chrono::milliseconds) -> bool
{
    unsupported("share::reachablePath");
    return false;
}

auto share::smbPath(std::wstring_view) noexcept -> bool
{
    unsupported("share::smbPath");
    return false;
}

auto share::askWindows(std::wstring_view) -> unsigned long
{
    unsupported("share::askWindows");
    return ERROR_NOT_SUPPORTED;
}

auto share::lastHeard(std::wstring_view, std::chrono::milliseconds, std::optional<std::chrono::milliseconds>) -> std::optional<bool>
{
    unsupported("share::lastHeard");
    return {};
}

auto share::listShares(std::wstring_view, unsigned long *error) -> std::vector<std::wstring>
{
    unsupported("share::listShares");
    if (error)
        *error = ERROR_NOT_SUPPORTED;
    return {};
}

void ShareIndexer::verifyNow(const std::wstring &)
{
    unsupported("ShareIndexer::verifyNow");
}

void ShareIndexer::checkReach(const std::wstring &)
{
    unsupported("ShareIndexer::checkReach");
}

void ShareIndexer::networkChanged()
{
    unsupported("ShareIndexer::networkChanged");
}

auto ShareIndexer::statuses() const -> std::vector<Status>
{
    unsupported("ShareIndexer::statuses");
    return {};
}

auto ShareIndexer::offline(std::wstring_view) const -> bool
{
    unsupported("ShareIndexer::offline");
    return false;
}

auto ContentScanner::decodeText(std::string_view) -> QString
{
    unsupported("ContentScanner::decodeText");
    return {};
}

auto DocExtractor::extractTableFile(std::wstring_view, std::int64_t, const std::function<bool ()> &) -> TableResult
{
    unsupported("DocExtractor::extractTableFile");
    return {};
}

auto wsl::distributions() -> std::vector<Distribution>
{
    unsupported("wsl::distributions");
    return {};
}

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

auto filetext::read(const std::wstring &, const Sources &, std::int64_t, const std::function<bool ()> &) -> Result
{
    unsupported("filetext::read");
    return {};
}

auto filetext::readHead(const std::wstring &, std::size_t) -> Head
{
    unsupported("filetext::readHead");
    return {};
}

auto webdav::clientDisabled() -> bool
{
    unsupported("webdav::clientDisabled");
    return false;
}

auto webdav::httpSignInBlocked(std::wstring_view) -> bool
{
    unsupported("webdav::httpSignInBlocked");
    return false;
}

auto webdav::clientRunning() -> bool
{
    unsupported("webdav::clientRunning");
    return false;
}

} // namespace ws
