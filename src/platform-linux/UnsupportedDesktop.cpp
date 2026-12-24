#include "Unsupported.h"
#include "../app/platform/ClipboardWatcher.h"
#include "../app/platform/ContentOpen.h"
#include "../app/platform/ContentReportPrint.h"
#include "../app/platform/DragOut.h"
#include "../app/platform/FileManagers.h"
#include "../app/platform/Http.h"
#include "../app/platform/Integrity.h"
#include "../app/platform/PaddleOcr.h"
#include "../app/platform/Paster.h"
#include "../app/platform/Power.h"
#include "../app/platform/SettingBroadcast.h"
#include "../app/platform/Shell.h"
#include "../app/platform/ShellContextMenu.h"
#include "../app/platform/ShortcutCapture.h"
#include "../app/platform/TaskbarSearch.h"
#include "../app/platform/TextRecognizer.h"
#include "../app/platform/WindowSearch.h"

namespace ws {

void ClipboardWatcher::recordHeldNow()
{
    unsupported("ClipboardWatcher::recordHeldNow");
}

auto paste::usableTarget(HWND) -> HWND
{
    unsupported("paste::usableTarget");
    return {};
}

auto takeCrashedReading(const QString &, const QString &) -> CrashedReading
{
    unsupported("takeCrashedReading");
    return {};
}

auto taskbar::isWindows11() -> bool
{
    unsupported("taskbar::isWindows11");
    return false;
}

auto taskbar::windowsSearchShown() -> bool
{
    unsupported("taskbar::windowsSearchShown");
    return false;
}

auto taskbar::windowsSearchInSettings() -> bool
{
    unsupported("taskbar::windowsSearchInSettings");
    return false;
}

auto taskbar::classicIconsCentred() -> bool
{
    unsupported("taskbar::classicIconsCentred");
    return false;
}

auto taskbar::buttonShortcut(const std::wstring &, const std::wstring &) -> std::wstring
{
    unsupported("taskbar::buttonShortcut");
    return {};
}

auto taskbar::buttonPinned(const std::wstring &) -> bool
{
    unsupported("taskbar::buttonPinned");
    return false;
}

auto http::proxyServer() -> QString
{
    unsupported("http::proxyServer");
    return {};
}

auto http::proxyFacts() -> QJsonObject
{
    unsupported("http::proxyFacts");
    return {};
}

auto http::get(const QString &, const QList<std::pair<QString, QString>> &, int, qsizetype, Session, const Progress &) -> Response
{
    unsupported("http::get");
    return {.error = ERROR_NOT_SUPPORTED};
}

auto http::download(const QString &, const QList<std::pair<QString, QString>> &, int, qint64, const Sink &, int) -> Response
{
    unsupported("http::download");
    return {.error = ERROR_NOT_SUPPORTED};
}

auto http::stream(const QString &, const QList<std::pair<QString, QString>> &, int, const Sink &) -> Response
{
    unsupported("http::stream");
    return {.error = ERROR_NOT_SUPPORTED};
}

void contentopen::open(const QString &, int, std::function<void (bool)>)
{
    unsupported("contentopen::open");
}

auto reportprint::print(const contentreport::Report &, const std::function<bool ()> &, HWND) -> Result
{
    unsupported("reportprint::print");
    return Result::Failed;
}

auto dragout::drag(const QStringList &, HWND, bool, const QImage &, QPoint) -> Outcome
{
    unsupported("dragout::drag");
    return Outcome::Failed;
}

auto dragout::inProgress() -> bool
{
    unsupported("dragout::inProgress");
    return false;
}

auto filemanager::customProgram(const QString &) -> QString
{
    unsupported("filemanager::customProgram");
    return {};
}

auto filemanager::kindOf(HWND) -> std::optional<Kind>
{
    unsupported("filemanager::kindOf");
    return {};
}

auto filemanager::arkeSettings() -> QJsonObject
{
    unsupported("filemanager::arkeSettings");
    return {};
}

auto filemanager::runInArke(const char *) -> bool
{
    unsupported("filemanager::runInArke");
    return false;
}

auto filemanager::installed(Kind) -> bool
{
    unsupported("filemanager::installed");
    return false;
}

auto filemanager::frontFolder(HWND) -> std::wstring
{
    unsupported("filemanager::frontFolder");
    return {};
}

auto filemanager::openOpusPreferences() -> bool
{
    unsupported("filemanager::openOpusPreferences");
    return false;
}

auto filemanager::opusPrefsFile() -> std::wstring
{
    unsupported("filemanager::opusPrefsFile");
    return {};
}

auto filemanager::opusRunning() -> bool
{
    unsupported("filemanager::opusRunning");
    return false;
}

auto filemanager::editOpusPrefs(const std::function<std::optional<QByteArray> (const QByteArray &)> &) -> PrefsEdit
{
    unsupported("filemanager::editOpusPrefs");
    return PrefsEdit::Failed;
}

auto integrity::processElevated() -> bool
{
    unsupported("integrity::processElevated");
    return false;
}

auto PaddleOcr::tryReadingModel(const QString &, const QString &, const QString &, QString *) -> bool
{
    unsupported("PaddleOcr::tryReadingModel");
    return false;
}

auto power::parseAction(const QString &) -> std::optional<Action>
{
    unsupported("power::parseAction");
    return {};
}

void power::execute(Action, std::function<void (QString)>)
{
    unsupported("power::execute");
}

void settingbroadcast::send(Area)
{
    unsupported("settingbroadcast::send");
}

void shell::open(const QString &, bool, std::function<void (bool)>)
{
    unsupported("shell::open");
}

void shell::reveal(const QString &)
{
    unsupported("shell::reveal");
}

void shell::reveal(const QStringList &)
{
    unsupported("shell::reveal");
}

void shell::revealInExplorer(const QString &)
{
    unsupported("shell::revealInExplorer");
}

auto shell::startUnelevated(const std::wstring &, const std::wstring &, const std::wstring &, StartFailure *) -> win32::UniqueHandle
{
    unsupported("shell::startUnelevated");
    return {};
}

auto shell::runsAsShellUser() -> bool
{
    unsupported("shell::runsAsShellUser");
    return false;
}

void shell::openUrl(const QString &)
{
    unsupported("shell::openUrl");
}

void shell::openUrlWith(const QString &, const QString &)
{
    unsupported("shell::openUrlWith");
}

void shell::openWith(const QString &, const QString &, std::function<void (bool)>)
{
    unsupported("shell::openWith");
}

auto shell::installedBrowsers() -> std::vector<InstalledBrowser>
{
    unsupported("shell::installedBrowsers");
    return {};
}

auto shell::installedTerminals() -> std::vector<TerminalChoice>
{
    unsupported("shell::installedTerminals");
    return {};
}

void shell::openTerminalIn(const QString &, const QString &, const QString &, std::function<void (bool)>, bool)
{
    unsupported("shell::openTerminalIn");
}

auto shell::openTerminalProgram(const QString &, const QString &, const QString &, std::function<void (bool)>, bool) -> bool
{
    unsupported("shell::openTerminalProgram");
    return false;
}

void shell::run(const QString &, std::function<void (bool)>)
{
    unsupported("shell::run");
}

void shell::emptyRecycleBin(std::function<void (const QString &)>)
{
    unsupported("shell::emptyRecycleBin");
}

void shell::runCustom(const QString &, const QString &, const QString &, std::function<void (bool)>, CommandOptions)
{
    unsupported("shell::runCustom");
}

void shell::runLine(const QString &, bool, std::function<void (bool)>, const QString &)
{
    unsupported("shell::runLine");
}

void shell::launchApp(const QString &, bool, std::function<void (bool)>)
{
    unsupported("shell::launchApp");
}

auto shell::prepareRecyclePaths(const QStringList &) -> QStringList
{
    unsupported("shell::prepareRecyclePaths");
    return {};
}

void shell::recycle(const QStringList &, HWND, std::function<void (bool)>)
{
    unsupported("shell::recycle");
}

void shell::rename(const QString &, const QString &, HWND, std::function<void (bool)>)
{
    unsupported("shell::rename");
}

void shell::copyText(const QString &)
{
    unsupported("shell::copyText");
}

void shell::copyFiles(const QStringList &)
{
    unsupported("shell::copyFiles");
}

void shell::cutFiles(const QStringList &)
{
    unsupported("shell::cutFiles");
}

auto shell::clipboardHasFiles() -> bool
{
    unsupported("shell::clipboardHasFiles");
    return false;
}

auto shell::canRunAsAdministrator(const QString &) -> bool
{
    unsupported("shell::canRunAsAdministrator");
    return false;
}

auto shell::pickFolder(HWND, const QString &, const QString &) -> QString
{
    unsupported("shell::pickFolder");
    return {};
}

auto shell::pickFile(HWND, const QString &, const std::vector<std::pair<QString, QString>> &) -> QString
{
    unsupported("shell::pickFile");
    return {};
}

auto shell::pickSaveFile(HWND, const QString &, const QString &, const QString &, const QString &) -> QString
{
    unsupported("shell::pickSaveFile");
    return {};
}

auto autostart::lastRead() -> std::optional<bool>
{
    unsupported("autostart::lastRead");
    return {};
}

auto shellcontext::invoke(const QStringList &, std::wstring_view, HWND) -> bool
{
    unsupported("shellcontext::invoke");
    return false;
}

auto captureForWindow(QWindow *, std::function<bool ()>) -> std::unique_ptr<ShortcutCapture>
{
    unsupported("captureForWindow");
    return {};
}

auto windowsearch::snapshot(Own) -> SearchResults
{
    unsupported("windowsearch::snapshot");
    return {};
}

auto windowsearch::matching(const SearchResults &, const QString &, bool) -> SearchResults
{
    unsupported("windowsearch::matching");
    return {};
}

auto windowsearch::activate(const SearchResult &) -> Activation
{
    unsupported("windowsearch::activate");
    return Activation::Refused;
}

} // namespace ws
