#include <gio/gdesktopappinfo.h>
#include "platform/Shell.h"
#include "ClipboardActions.h"
#include "FileTransfer.h"
#include "OpenUri.h"
#include "ProgramFile.h"
#include "ProgramFile.h"
#include "DesktopSearch.h"
#include "PiePlatform.h"
#include "platform/ContentOpen.h"
#include "NativePath.h"
#include "RemoteCopy.h"
#include "RemoteFs.h"
#include "ShareOpen.h"
#include "Unc.h"
#include "Unsupported.h"
#include "desktop/Select.h"
#include "desktop/ShellControls.h"
#include <fcntl.h>
#include <QClipboard>
#include <QAction>
#include <QApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QApplication>
#include <QMessageBox>
#include <QPushButton>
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
namespace {
bool detached(const QString& program, const QStringList& args, const QString& cwd = {})
{
    QProcess process;
    process.setProcessEnvironment(opening::cleanEnvironment());
    process.setProgram(program);
    process.setArguments(args);
    if (!cwd.isEmpty()) process.setWorkingDirectory(cwd);
    return process.startDetached();
}
void linkFailed()
{
    if (auto* handler=qApp->property("linkError").value<QAction*>()) handler->trigger();
}
void installLinks() { opening::handleLinks(linkFailed); }
Q_COREAPP_STARTUP_FUNCTION(installLinks)
}
namespace {
// done 在工作线程调用。退出时取消，由引擎清掉没做完的部分。
void transferFiles(filetransfer::Request job,std::function<void(filetransfer::Result)> done)
{
    const std::shared_ptr<GCancellable> stop(g_cancellable_new(),g_object_unref);
    const auto quit=QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[stop]{g_cancellable_cancel(stop.get());},Qt::DirectConnection);
    QThreadPool::globalInstance()->start([job=std::move(job),stop,quit,done=std::move(done)]() mutable {
        job.cancel=stop.get();
        const auto result=filetransfer::run(job);
        QObject::disconnect(quit);
        done(result);
    });
}
}
void pasteLocalFiles(const QString& folder,std::function<void(QString)> done,std::function<void(int)> progress)
{
    filetransfer::Request job;
    const auto* mime=QGuiApplication::clipboard()->mimeData();
    for (const auto& url:mime ? mime->urls() : QList<QUrl>()) {
        auto* file=g_file_new_for_uri(url.toEncoded());
        char* path=url.isLocalFile() && url.host().isEmpty() ? g_file_get_path(file) : nullptr;
        if (path) job.sources.append(path);
        g_free(path);
        g_object_unref(file);
        if (!path) return done(QCoreApplication::translate("ws::FileTransfer","剪贴板里有不在本机上的文件，无法直接粘贴。"));
    }
    if (job.sources.isEmpty()) return done(QCoreApplication::translate("ws::Launcher","剪贴板里没有文件：先在别处复制或剪切文件"));
    job.folder=posix::native(folder);
    job.move=mime && mime->data(u"application/x-kde-cutselection"_s)=="1";
    if (progress) job.progress=[progress](int percent){QMetaObject::invokeMethod(qApp,[=]{progress(percent);});};
    transferFiles(std::move(job),[done](const filetransfer::Result& result){
        QMetaObject::invokeMethod(qApp,[done,why=result.text()]{done(why);});
    });
}
void pieplatform::transfer(const std::vector<std::wstring>& files,const QString& folder,bool move,std::function<void(bool)> done)
{
    filetransfer::Request job;
    for (const auto& wide:files) job.sources.append(posix::native(QDir::cleanPath(QString::fromStdWString(wide))));
    job.folder=posix::native(folder);
    job.move=move;
    transferFiles(std::move(job),[done](const filetransfer::Result& result){done(bool(result));});
}
void openPluginTarget(const QString& target,const QString& args,const QString& cwd,std::function<void(bool)> done)
{
    if (args.isEmpty() && cwd.isEmpty() && QDir::isAbsolutePath(target))
        return shell::open(target,false,std::move(done));
    QThreadPool::globalInstance()->start([=] {
        auto program=target;
        if (!program.contains(u'/')) program=QStandardPaths::findExecutable(program);
        const bool ok=QDir::isAbsolutePath(program) && QFileInfo(program).isExecutable()
            && (cwd.isEmpty() || QDir::isAbsolutePath(cwd)) && detached(program,QProcess::splitCommand(args),cwd);
        if (done) done(ok);
    });
}

namespace {
void tell(const QString& title, const QString& text = {}, std::function<void()> clicked = {});
bool openPath(const QByteArray& path);
// 确认框。回车和 Esc 都是取消。
void askToRun(const QByteArray& path)
{
    const auto name = QFileInfo(QFile::decodeName(path)).fileName();
    const auto text = opening::explain({opening::Issue::NeedsPermission, {}}, name);
    QMetaObject::invokeMethod(qApp, [path, name, text] {
        if (!qobject_cast<QApplication*>(qApp)) return tell(text);
        auto* box = new QMessageBox(QMessageBox::Warning, u"LinuxShun"_s, text);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowFlag(Qt::WindowStaysOnTopHint);
        box->setTextFormat(Qt::PlainText);
        auto* allow = box->addButton(QCoreApplication::translate("ws::Launcher", "允许并运行"), QMessageBox::AcceptRole);
        auto* cancel = box->addButton(QCoreApplication::translate("ws::Launcher", "取消"), QMessageBox::RejectRole);
        box->setDefaultButton(cancel);
        box->setEscapeButton(cancel);
        QObject::connect(box, &QMessageBox::finished, box, [box, allow, path, name] {
            if (box->clickedButton() != allow) return;
            QThreadPool::globalInstance()->start([path, name] {
                const auto result = opening::allowProgram(path);
                if (result) openPath(path);
                else tell(opening::explain(result, name));
            });
        });
        box->show();
        box->raise();
        box->activateWindow();
    }, Qt::QueuedConnection);
}
// 打开本机文件。原因已经告诉用户的返回 true，调用方不再另报“打不开”。
bool openPath(const QByteArray& path)
{
    const auto name = QFileInfo(QFile::decodeName(path)).fileName();
    const auto result = opening::openFile(path, [name](const opening::Outcome& later) {
        if (!QCoreApplication::closingDown()) tell(opening::explain(later, name));
    });
    if (result.issue == opening::Issue::Missing) return false;
    if (result.issue == opening::Issue::NeedsPermission) askToRun(path);
    else if (!result) tell(opening::explain(result, name));
    return true;
}
}

bool launchDesktop(const QString& path)
{
    const auto id = appIdOf(path);
    GDesktopAppInfo* info = nullptr;
    if (!id.isEmpty() && !id.contains(u'/')) info = g_desktop_app_info_new(id.toUtf8());
    else if (path.startsWith(u'/')) {
        if (path.endsWith(u".desktop")) info = g_desktop_app_info_new_from_filename(posix::native(path));
        else {
            const QByteArray raw = posix::native(path);
            if (raw != path.toUtf8() || !QFileInfo(path).isFile()) return false;
            if (opening::isProgram(raw)) return openPath(raw);
            return QFileInfo(path).isExecutable() && detached(path, {});
        }
    }
    if (!info) return false;
    auto* ctx = opening::launchContext();
    GError* error = nullptr;
    const bool ok = g_app_info_launch(G_APP_INFO(info), nullptr, ctx, &error);
    g_object_unref(ctx);
    if (error) { qWarning("GIO launch failed: %d", error->code); g_error_free(error); }
    g_object_unref(info);
    return ok;
}

namespace {
void tell(const QString& title, const QString& text, std::function<void()> clicked)
{
    QMetaObject::invokeMethod(qApp, [=] {
        qWarning("Cannot open a file");
        if (const auto offer = qApp->property("offerAction").value<std::shared_ptr<OfferAction>>()) (*offer)(title, text, clicked);
    }, Qt::QueuedConnection);
}
// 先问再下载。通知点了才开始，下载在工作线程，完成后用默认程序打开只读副本。
void offerDownload(const QString& path)
{
    const auto name = path.section(u'\\', -1);
    const auto say = [](const char* text) { return QCoreApplication::translate("ws::Launcher", text); };
    tell(say("没有能直接打开“%1”的程序").arg(name), say("点此下载到本机后打开。打开的是只读副本，改动不会写回服务器。"), [path, name, say] {
        QThreadPool::globalInstance()->start([path, name, say] {
            const auto copy = net::fetch(path, 0, [] { return QCoreApplication::closingDown(); });
            if (copy.path.isEmpty()) return tell(say("没能下载“%1”（错误 %2），请检查网络和本机的剩余空间。").arg(name).arg(copy.error));
            if (opening::isProgram(QFile::encodeName(copy.path)))
                return tell(QCoreApplication::translate("ws::Launcher", "“%1”是服务器上的程序文件，请先复制到本机再打开。").arg(name));
            if (!opening::openUri(opening::fileUri(QFile::encodeName(copy.path)))) tell(say("没有能打开“%1”的程序").arg(name));
        });
    });
}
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
QByteArray fileUri(const QString& path) { return opening::fileUri(posix::native(path)); }
bool openLocal(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || !nativeExists(path)) return false;
    return openPath(posix::native(path));
}
// 有程序能处理这种地址才算能打开。
bool openAddress(const QUrl& url)
{
    auto* const info = g_app_info_get_default_for_uri_scheme(url.scheme().toUtf8());
    if (!info) return false;
    g_object_unref(info);
    return opening::openUri(url.toEncoded(QUrl::FullyEncoded));
}
// WebDAV 文件夹先交给认识 dav 地址的文件管理器，没有再用浏览器。
QList<QUrl> addresses(const QString& path, bool folder)
{
    QUrl url = net::urlOf(path.toStdWString());
    QList<QUrl> list;
    if (folder && url.scheme().startsWith(u"http"))
        for (const auto& scheme : {u"webdav"_s, u"dav"_s}) {
            list << url;
            list.last().setScheme(url.scheme() == u"https" ? scheme + u's' : scheme);
        }
    list << url;
    return list;
}
// 服务器上的文件：已挂载的路径、系统里处理这种地址的程序。都没有时由用户决定是否下载。
bool openRemote(const QString& path)
{
    const auto local = QString::fromStdWString(unc::preferredOpenPath(path.toStdWString()));
    if (local.startsWith(u'/')) return openLocal(local);
    net::Item item;
    const bool folder = !net::stat(path.toStdWString(), item) && (item.attributes & FILE_ATTRIBUTE_DIRECTORY);
    for (const auto& url : addresses(path, folder))
        if (openAddress(url)) return true;
    if (folder) {
        tell(QCoreApplication::translate("ws::Launcher", "没有能打开 %1 地址的程序，请安装支持它的文件管理器，或先在系统里挂载这个共享。")
            .arg(net::urlOf(path.toStdWString()).scheme()));
        return true;
    }
    offerDownload(path);
    return true;
}
void setFiles(const QStringList& paths, bool cut)
{
    auto* mime = new QMimeData;
    QList<QUrl> urls;
    for (const auto& path : paths) {
        const auto local = QString::fromStdWString(unc::preferredOpenPath(path.toStdWString()));
        urls << (local.startsWith(u'/') ? QUrl::fromEncoded(fileUri(local)) : net::urlOf(path.toStdWString()));
    }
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
    perform([=] { return !admin && (path.startsWith(u"\\\\") ? openRemote(path) : openLocal(path)); }, std::move(done));
}
void openWith(const QString& program, const QString& path, Done done)
{
    perform([program, path = QString::fromStdWString(unc::preferredOpenPath(path.toStdWString()))] { return !program.isEmpty() && posix::native(path) == path.toUtf8() && QFileInfo::exists(path) && detached(program, {path}); }, std::move(done));
}
void run(const QString& command, Done done)
{
    if (command == u"file:///") return perform([] { return opening::openUri("file:///"); }, std::move(done));
    if (command == u"trash:/") return perform([] { return opening::openUri("trash:///"); }, std::move(done));
    const auto page = desktop::get<desktop::ShellControls>().settingsCommand(command);
    if (page.isEmpty()) unsupported("shell::run");
    perform([page] { return !page.isEmpty() && detached(page.first(), page.mid(1)); }, std::move(done));
}

std::vector<InstalledBrowser> installedBrowsers()
{
    std::vector<InstalledBrowser> result;
    auto* handlers=g_app_info_get_all_for_type("x-scheme-handler/https");
    for (auto* node=handlers;node;node=node->next) {
        auto* info=G_APP_INFO(node->data);
        if (!G_IS_DESKTOP_APP_INFO(info) || !g_app_info_should_show(info)) continue;
        const auto id=QString::fromUtf8(g_app_info_get_id(info));
        if (!id.isEmpty()) result.push_back({QString::fromUtf8(g_app_info_get_display_name(info)),id});
    }
    g_list_free_full(handlers,g_object_unref);
    return result;
}
void openUrlWith(const QString& program,const QString& value)
{
    perform([=]{
        const QUrl url(value,QUrl::StrictMode);
        if (!url.isValid() || (url.scheme()!=u"https" && url.scheme()!=u"http")) return false;
        if (program.startsWith(u'/') && !program.endsWith(u".desktop")) return detached(program,{url.toString()});
        auto* info=program.startsWith(u'/') ? g_desktop_app_info_new_from_filename(posix::native(program))
                                            : g_desktop_app_info_new(program.toUtf8());
        if (!info) return false;
        auto encoded=url.toEncoded();
        auto* list=g_list_append(nullptr,encoded.data());
        auto* ctx=opening::launchContext();
        const auto ok=g_app_info_launch_uris(G_APP_INFO(info),list,ctx,nullptr);
        g_list_free(list);
        g_object_unref(ctx);
        g_object_unref(info);
        return bool(ok);
    },[](bool ok) {
        if (!ok) QMetaObject::invokeMethod(qApp,linkFailed,Qt::QueuedConnection);
    });
}
void openUrl(const QString& value)
{
    const QUrl url(value);
    if (!url.isValid() || (url.scheme() != u"https" && url.scheme() != u"http" && url.scheme() != u"mailto")
        || !QDesktopServices::openUrl(url)) {
        qWarning("Cannot open external link");
        QMetaObject::invokeMethod(qApp, linkFailed, Qt::QueuedConnection);
    }
}
void reveal(const QStringList& paths)
{
    if (paths.isEmpty()) return;
    perform([paths] {
        QStringList urls;
        const auto first = QString::fromStdWString(unc::preferredOpenPath(paths.first().toStdWString()));
        if (!first.startsWith(u'/')) { // 服务器上的：打开所在的文件夹
            const auto parent = first.section(u'\\', 0, -2);
            return openRemote(parent.count(u'\\') > 2 ? parent : first);
        }
        for (const auto& path : paths) urls << QString::fromLatin1(fileUri(QString::fromStdWString(unc::preferredOpenPath(path.toStdWString()))));
        QDBusInterface manager(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s, u"org.freedesktop.FileManager1"_s);
        QDBusReply<void> reply = manager.call(u"ShowItems"_s, urls, QString());
        return reply.isValid() || openLocal(QFileInfo(first).absolutePath());
    }, {});
}
void reveal(const QString& path) { reveal(QStringList{path}); }
void revealInExplorer(const QString& path) { reveal(path); }

std::vector<TerminalChoice> installedTerminals()
{
    std::vector<TerminalChoice> rows {{u"auto"_s, QCoreApplication::translate("ws::SettingsEditor", "自动选择")}};
    for (const auto& name : {u"konsole"_s, u"kitty"_s, u"alacritty"_s, u"x-terminal-emulator"_s,
             u"xdg-terminal-exec"_s, u"gnome-terminal"_s, u"ptyxis"_s, u"xfce4-terminal"_s, u"foot"_s})
        if (!QStandardPaths::findExecutable(name).isEmpty()) rows.push_back({name, name});
    rows.push_back({u"custom"_s, QCoreApplication::translate("ws::SettingsEditor", "自定义")});
    return rows;
}
bool openTerminalProgram(const QString&, const QString& program, const QString& folder, Done done, bool admin)
{
    const bool valid = !program.isEmpty() && !folder.isEmpty() && posix::native(folder) == folder.toUtf8();
    perform([=] {
        if (!valid || !QFileInfo(folder).isDir()) return false;
        QStringList args;
        const auto name=QFileInfo(program).fileName();
        if (name == u"konsole") args << u"--workdir"_s << folder;
        // 这几个终端的窗口由常驻进程创建，只给工作目录不一定生效。
        else if (name == u"gnome-terminal" || name == u"xfce4-terminal") args << u"--working-directory="_s + folder;
        else if (name == u"ptyxis") args << u"--new-window"_s << u"--working-directory="_s + folder;
        if (admin) {
            if (name==u"kitty" || name==u"gnome-terminal" || name==u"ptyxis") args << u"--"_s;
            else if (name==u"xfce4-terminal") args << u"-x"_s;
            else if (name!=u"foot" && name!=u"xdg-terminal-exec") args << u"-e"_s;
            args << u"pkexec"_s << u"--keep-cwd"_s << u"/bin/bash"_s << u"-i"_s;
            if (QStandardPaths::findExecutable(u"pkexec"_s).isEmpty()) return false;
        }
        return detached(program, args, folder);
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
    const auto place = QString::fromStdWString(unc::preferredOpenPath(folder.toStdWString()));
    if (net::isRemote(place)) {
        tell(QCoreApplication::translate("ws::Launcher", "终端只能在本机路径里打开，请先在系统里挂载这个共享。"));
        return;
    }
    openTerminalProgram(choice, program, place, std::move(done), admin);
}

QStringList prepareRecyclePaths(const QStringList& paths)
{
    QStringList result;
    for (auto path : paths) {
        if (!path.startsWith(u'/') || path == u"/" || QDir::cleanPath(path) != path || posix::native(path).isEmpty()) return {};
        if (!result.contains(path)) result << path;
    }
    return result;
}
void recycle(const QStringList& paths, HWND, Done done)
{
    perform([paths] {
        auto items = prepareRecyclePaths(paths);
        if (items.isEmpty()) return false;
        for (const auto& item : items) {
            auto* file = g_file_new_for_path(posix::native(item));
            GError* error = nullptr;
            const bool ok = g_file_trash(file, nullptr, &error);
            g_object_unref(file);
            if (error) { qWarning("GIO trash failed: %d", error->code); g_error_free(error); }
            if (!ok) return false;
        }
        return true;
    }, std::move(done));
}
void rename(const QString& path, const QString& name, HWND, Done done)
{
    perform([=] {
        if (!path.startsWith(u'/') || name.isEmpty() || name.contains(u'/') || name == u".." || name == u".") return false;
        const auto from = posix::native(path);
        const auto leaf = posix::native(name);
        if (from.isEmpty() || leaf.isEmpty() || leaf.contains('/')) return false;
        const auto parent = from.left(from.lastIndexOf('/')+1);
        const auto limit = ::pathconf(parent, _PC_NAME_MAX);
        if (limit > 0 && leaf.size() > limit) return false;
        const auto target = parent + leaf;
        return ::renameat2(AT_FDCWD, from, AT_FDCWD, target, RENAME_NOREPLACE) == 0;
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

void contentopen::open(const QString& path, int line, std::function<void(bool)> done)
{
    shell::perform([path = QString::fromStdWString(unc::preferredOpenPath(path.toStdWString())),line] {
        if (net::isRemote(path)) return shell::openRemote(path);
        const auto raw = posix::native(path);
        if (!raw.startsWith('/')) return false;
        if (line > 0 && raw == path.toUtf8()) {
            auto* file = g_file_new_for_path(raw);
            auto* handler = g_file_query_default_handler(file, nullptr, nullptr);
            g_object_unref(file);
            if (handler) {
                const auto program = QString::fromUtf8(g_app_info_get_executable(handler));
                g_object_unref(handler);
                const auto name = QFileInfo(program).fileName();
                if (name == u"kate" || name == u"kwrite" ) {
                    if (detached(program, {u"--line"_s, QString::number(line),path})) return true;
                } else if (name == u"code" || name == u"codium" || name == u"code-insiders") {
                    if (detached(program,{u"--goto"_s,path + u':' + QString::number(line)})) return true;
                }
            }
        }
        return shell::openLocal(path);
    },std::move(done));
}
}
