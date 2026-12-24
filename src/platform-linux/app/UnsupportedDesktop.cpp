#include "Unsupported.h"
#include "McpClients.h"
#include <QThreadPool>
#include "platform/ClipboardWatcher.h"
#include "platform/ContentOpen.h"
#include "platform/ContentReportPrint.h"
#include "platform/DragOut.h"
#include "platform/FileManagers.h"
#include "platform/Http.h"
#include "platform/Integrity.h"
#include "platform/PaddleOcr.h"
#include "platform/Paster.h"
#include "platform/Power.h"
#include "platform/SettingBroadcast.h"
#include "platform/Shell.h"
#include "platform/ShellContextMenu.h"
#include "platform/ShortcutCapture.h"
#include "platform/TaskbarSearch.h"
#include "platform/TextRecognizer.h"
#include "platform/WindowSearch.h"

namespace ws {
namespace {
void failOnWorker(std::function<void(bool)> done)
{
    if (done)
        QThreadPool::globalInstance()->start([done = std::move(done)] { done(false); });
}
}

void mcpclients::connect(const QString& id, QObject* context, std::function<void(Result)> done)
{
    unsupported("mcpclients::connect");
    if (!done) return;
    auto fail = [done = std::move(done)] { done({.message = QStringLiteral("not implemented on Linux: mcpclients::connect")}); };
    if (id == QStringLiteral("claude-code") && context)
        QMetaObject::invokeMethod(context, std::move(fail), Qt::QueuedConnection);
    else
        fail();
}

void mcpclients::installSkill(const QString&, QObject* context, std::function<void(Result)> done)
{
    unsupported("mcpclients::installSkill");
    if (!done) return;
    auto fail = [done = std::move(done)] { done({.message = QStringLiteral("not implemented on Linux: mcpclients::installSkill")}); };
    if (context && context->thread() != QThread::currentThread())
        QMetaObject::invokeMethod(context, std::move(fail), Qt::QueuedConnection);
    else
        fail();
}

void ClipboardWatcher::recordHeldNow()
{
    unsupported("ClipboardWatcher::recordHeldNow");
}

auto paste::usableTarget(HWND) -> HWND
{
    unsupported("paste::usableTarget");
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

void contentopen::open(const QString &, int, std::function<void (bool)> done)
{
    unsupported("contentopen::open");
    failOnWorker(std::move(done));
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


auto power::parseAction(const QString &) -> std::optional<Action>
{
    unsupported("power::parseAction");
    return {};
}

void power::execute(Action, std::function<void (QString)> done)
{
    unsupported("power::execute");
    if (done) done(QStringLiteral("not implemented on Linux: power::execute"));
}

void settingbroadcast::send(Area)
{
    unsupported("settingbroadcast::send");
}





auto shell::startUnelevated(const std::wstring &, const std::wstring &, const std::wstring &, StartFailure *failure) -> win32::UniqueHandle
{
    unsupported("shell::startUnelevated");
    if (failure) *failure = {"not implemented on Linux", ERROR_NOT_SUPPORTED};
    return {};
}

auto shell::runsAsShellUser() -> bool
{
    unsupported("shell::runsAsShellUser");
    return false;
}


void shell::openUrlWith(const QString &, const QString &)
{
    unsupported("shell::openUrlWith");
}


auto shell::installedBrowsers() -> std::vector<InstalledBrowser>
{
    unsupported("shell::installedBrowsers");
    return {};
}




void shell::run(const QString &, std::function<void (bool)> done)
{
    unsupported("shell::run");
    failOnWorker(std::move(done));
}

void shell::emptyRecycleBin(std::function<void (const QString &)> done)
{
    unsupported("shell::emptyRecycleBin");
    if (done) QThreadPool::globalInstance()->start([done = std::move(done)] {
        done(QStringLiteral("not implemented on Linux: shell::emptyRecycleBin"));
    });
}

void shell::runCustom(const QString &, const QString &, const QString &, std::function<void (bool)> done, CommandOptions)
{
    unsupported("shell::runCustom");
    failOnWorker(std::move(done));
}

void shell::runLine(const QString &, bool, std::function<void (bool)> done, const QString &)
{
    unsupported("shell::runLine");
    failOnWorker(std::move(done));
}









auto shell::canRunAsAdministrator(const QString &) -> bool
{
    unsupported("shell::canRunAsAdministrator");
    return false;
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
