#include <gio/gdesktopappinfo.h>
#include "platform/Shell.h"
#include "DesktopSearch.h"
#include "Unsupported.h"
#include <fcntl.h>
#include <QClipboard>
#include <QAction>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDesktopServices>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMimeData>
#include <QProcess>
#include <QStandardPaths>
#include <QThreadPool>

using namespace Qt::StringLiterals;
namespace ws {
bool launchDesktop(const QString& path)
{
    const auto id = appIdOf(path);
    if (id.isEmpty() && path.startsWith(u'/') && QFileInfo(path).isFile() && QFileInfo(path).isExecutable())
        return QProcess::startDetached(path, {});
    if (id.isEmpty() || id.contains(u'/')) return false;
    auto* info = g_desktop_app_info_new(id.toUtf8().constData());
    if (!info) return false;
    GError* error = nullptr;
    const bool ok = g_app_info_launch(G_APP_INFO(info), nullptr, nullptr, &error);
    if (error) { qWarning("GIO launch failed: %d", error->code); g_error_free(error); }
    g_object_unref(info);
    return ok;
}

namespace shell {
namespace {
using Done = std::function<void(bool)>;
void perform(std::function<bool()> job, Done done)
{
    QThreadPool::globalInstance()->start([job = std::move(job), done = std::move(done)] {
        const bool ok = job();
        if (done) done(ok);
        else if (!ok) qWarning("Desktop action failed");
    });
}
bool openLocal(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || !QFileInfo::exists(path)) return false;
    GError* error = nullptr;
    bool ok = g_app_info_launch_default_for_uri(QUrl::fromLocalFile(path).toEncoded().constData(), nullptr, &error);
    if (error) { qWarning("GIO open failed: %d", error->code); g_error_free(error); }
    return ok;
}
void setFiles(const QStringList& paths, bool cut)
{
    auto* mime = new QMimeData;
    QList<QUrl> urls;
    for (const auto& path : paths) urls << QUrl::fromLocalFile(path);
    mime->setUrls(urls);
    mime->setData(u"application/x-kde-cutselection"_s, cut ? "1" : "0");
    QGuiApplication::clipboard()->setMimeData(mime);
}
}
void launchApp(const QString& path, bool admin, Done done)
{
    perform([=] { return !admin && launchDesktop(path); }, std::move(done));
}
void open(const QString& path, bool admin, Done done)
{
    perform([=] { return !admin && openLocal(path); }, std::move(done));
}
void openWith(const QString& program, const QString& path, Done done)
{
    perform([=] { return !program.isEmpty() && QFileInfo::exists(path) && QProcess::startDetached(program, {path}); }, std::move(done));
}
void openUrl(const QString& value)
{
    const QUrl url(value);
    if (!url.isValid() || (url.scheme() != u"https" && url.scheme() != u"http" && url.scheme() != u"mailto")
        || !QDesktopServices::openUrl(url)) {
        qWarning("Cannot open external link");
        QMetaObject::invokeMethod(qApp, [] {
            if (auto* handler = qApp->property("linkError").value<QAction*>()) handler->trigger();
        }, Qt::QueuedConnection);
    }
}
void reveal(const QStringList& paths)
{
    if (paths.isEmpty()) return;
    perform([paths] {
        QStringList urls;
        for (const auto& path : paths) urls << QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
        QDBusInterface manager(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s, u"org.freedesktop.FileManager1"_s);
        QDBusReply<void> reply = manager.call(u"ShowItems"_s, urls, QString());
        return reply.isValid() || openLocal(QFileInfo(paths.first()).absolutePath());
    }, {});
}
void reveal(const QString& path) { reveal(QStringList{path}); }
void revealInExplorer(const QString& path) { reveal(path); }

std::vector<TerminalChoice> installedTerminals()
{
    std::vector<TerminalChoice> rows {{u"auto"_s, QCoreApplication::translate("ws::SettingsEditor", "自动选择")}};
    for (const auto& name : {u"konsole"_s, u"kitty"_s, u"alacritty"_s, u"x-terminal-emulator"_s})
        if (!QStandardPaths::findExecutable(name).isEmpty()) rows.push_back({name, name});
    rows.push_back({u"custom"_s, QCoreApplication::translate("ws::SettingsEditor", "自定义")});
    return rows;
}
bool openTerminalProgram(const QString&, const QString& program, const QString& folder, Done done, bool admin)
{
    const bool valid = !admin && !program.isEmpty() && !folder.isEmpty();
    perform([=] {
        if (!valid || !QFileInfo(folder).isDir()) return false;
        QStringList args;
        if (QFileInfo(program).fileName() == u"konsole") args << u"--workdir"_s << folder;
        return QProcess::startDetached(program, args, folder);
    }, std::move(done));
    return valid;
}
void openTerminalIn(const QString& choice, const QString& command, const QString& folder, Done done, bool admin)
{
    const auto list = installedTerminals();
    QString program;
    for (const auto& row : list) {
        if (row.id == u"custom" || row.id == u"auto") continue;
        if (choice.isEmpty() || choice == u"auto" || row.id == choice) { program = row.id; break; }
    }
    if (choice == u"custom") program = command;
    openTerminalProgram(choice, program, folder, std::move(done), admin);
}

QStringList prepareRecyclePaths(const QStringList& paths)
{
    QStringList result;
    for (auto path : paths) {
        if (!path.startsWith(u'/') || path == u"/" || QDir::cleanPath(path) != path) return {};
        if (!result.contains(path)) result << path;
    }
    return result;
}
void recycle(const QStringList& paths, HWND, Done done)
{
    perform([paths] {
        auto items = prepareRecyclePaths(paths);
        if (items.isEmpty()) return false;
        for (const auto& item : items) if (!QFile::moveToTrash(item)) return false;
        return true;
    }, std::move(done));
}
void rename(const QString& path, const QString& name, HWND, Done done)
{
    perform([=] {
        if (!path.startsWith(u'/') || name.isEmpty() || name.contains(u'/') || name == u".." || name == u".") return false;
        const auto target = QFileInfo(path).dir().filePath(name);
        return ::renameat2(AT_FDCWD, QFile::encodeName(path), AT_FDCWD, QFile::encodeName(target), RENAME_NOREPLACE) == 0;
    }, std::move(done));
}
void copyText(const QString& value) { QGuiApplication::clipboard()->setText(value); }
void copyFiles(const QStringList& paths) { setFiles(paths, false); }
void cutFiles(const QStringList& paths) { setFiles(paths, true); }
bool clipboardHasFiles() { auto* mime = QGuiApplication::clipboard()->mimeData(); return mime && mime->hasUrls(); }
QString pickFolder(HWND, const QString& title, const QString& start) { return QFileDialog::getExistingDirectory(nullptr, title, start); }
QString pickFile(HWND, const QString& title, const std::vector<std::pair<QString, QString>>& filters)
{
    QStringList patterns;
    for (const auto& [label, pattern] : filters) patterns << label + u" ("_s + QString(pattern).replace(u';', u' ') + u')';
    return QFileDialog::getOpenFileName(nullptr, title, {}, patterns.join(u";;"_s));
}
QString pickSaveFile(HWND, const QString& title, const QString& name, const QString& label, const QString& suffix)
{
    return QFileDialog::getSaveFileName(nullptr, title, name, label + u" (*."_s + suffix + u')');
}
}
}
