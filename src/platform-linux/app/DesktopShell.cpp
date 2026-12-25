#include <gio/gdesktopappinfo.h>
#include "platform/Shell.h"
#include "DesktopSearch.h"
#include "PiePlatform.h"
#include "platform/ContentOpen.h"
#include "NativePath.h"
#include "RemoteCopy.h"
#include "RemoteFs.h"
#include "ShareOpen.h"
#include "Unc.h"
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
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThreadPool>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
const char* const privateKeys[] = {"QT_QUICK_CONTROLS_STYLE", "QT_QUICK_BACKEND", "QSG_RHI_BACKEND",
    "WINSHUN_APP_TEST", "WINSHUN_UPDATE_FEED", "WINSHUN_PREVIEW", "WS_PLUGIN_DIR", "WS_DATA_DIR",
    "WS_COMPONENTS_DIR", "WS_APP_DIR", "WS_LOCALE", "WS_THEME"};
bool detached(const QString& program, const QStringList& args, const QString& cwd = {})
{
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    for (auto* key : privateKeys) env.remove(QString::fromLatin1(key));
    process.setProcessEnvironment(env);
    process.setProgram(program);
    process.setArguments(args);
    if (!cwd.isEmpty()) process.setWorkingDirectory(cwd);
    return process.startDetached();
}
GAppLaunchContext* launchContext()
{
    auto* ctx = g_app_launch_context_new();
    for (auto* key : privateKeys) g_app_launch_context_unsetenv(ctx,key);
    return ctx;
}
bool launchUri(const QByteArray& uri)
{
    auto* ctx = launchContext();
    GError* error = nullptr;
    const bool ok = !uri.isEmpty() && g_app_info_launch_default_for_uri(uri, ctx, &error);
    if (error) { qWarning("GIO open failed: %d", error->code); g_error_free(error); }
    g_object_unref(ctx);
    return ok;
}
}
void pasteLocalFiles(const QString& folder,std::function<void(bool)> done)
{
    const auto* mime=QGuiApplication::clipboard()->mimeData();
    if (!mime || !folder.startsWith(u'/')) return done(false);
    const bool cut=mime->data(u"application/x-kde-cutselection"_s)=="1";
    QStringList args{u"--noninteractive"_s, cut ? u"move"_s : u"copy"_s};
    for (const auto& url:mime->urls()) {
        if (!url.isLocalFile() || !url.host().isEmpty() || url.toLocalFile()==u"/") return done(false);
        args.append(url.toString(QUrl::FullyEncoded));
    }
    if (args.size()==2) return done(false);
    args.append(QUrl::fromLocalFile(folder+u'/').toString(QUrl::FullyEncoded));
    auto* job=new QProcess(qApp);
    auto env=QProcessEnvironment::systemEnvironment();
    for (auto* name:privateKeys) env.remove(QString::fromLatin1(name));
    job->setProcessEnvironment(env);
    job->setStandardOutputFile(QProcess::nullDevice());
    job->setStandardErrorFile(QProcess::nullDevice());
    auto finish=[job,done](bool ok){
        if (!ok) qWarning("KIO paste failed");
        job->deleteLater();
        done(ok);
    };
    QObject::connect(job,&QProcess::finished,job,[finish](int code,QProcess::ExitStatus status){finish(!code && status==QProcess::NormalExit);});
    QObject::connect(job,&QProcess::errorOccurred,job,[finish](QProcess::ProcessError e){if (e==QProcess::FailedToStart) finish(false);});
    job->start(u"/usr/bin/kioclient"_s,args);
}
void pieplatform::transfer(const std::vector<std::wstring>& files,const QString& folder,bool move,std::function<void(bool)> done)
{
    QThreadPool::globalInstance()->start([files,folder,move,done] {
        bool ok=!files.empty();
        for (const auto& wide : files) {
            const auto path=QString::fromStdWString(wide);
            if (!path.startsWith(u'/') || path==u"/" || QDir::cleanPath(path)!=path) {ok=false;break;}
            auto* src=g_file_new_for_path(posix::native(path));
            auto* dest=g_file_new_for_path(posix::native(QDir(folder).filePath(QFileInfo(path).fileName())));
            GError* error=nullptr;
            ok=move ? g_file_move(src,dest,G_FILE_COPY_NOFOLLOW_SYMLINKS,nullptr,nullptr,nullptr,&error)
                    : g_file_copy(src,dest,G_FILE_COPY_NOFOLLOW_SYMLINKS,nullptr,nullptr,nullptr,&error);
            g_object_unref(src);
            g_object_unref(dest);
            if (error) { qWarning("File operation failed (%d)",error->code); g_error_free(error); }
            if (!ok) break;
        }
        done(ok);
    });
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

bool launchDesktop(const QString& path)
{
    const auto id = appIdOf(path);
    GDesktopAppInfo* info = nullptr;
    if (!id.isEmpty() && !id.contains(u'/')) info = g_desktop_app_info_new(id.toUtf8());
    else if (path.startsWith(u'/')) {
        if (path.endsWith(u".desktop")) info = g_desktop_app_info_new_from_filename(posix::native(path));
        else return posix::native(path)==path.toUtf8() && QFileInfo(path).isFile()
            && QFileInfo(path).isExecutable() && detached(path, {});
    }
    if (!info) return false;
    auto* ctx = launchContext();
    GError* error = nullptr;
    const bool ok = g_app_info_launch(G_APP_INFO(info), nullptr, ctx, &error);
    g_object_unref(ctx);
    if (error) { qWarning("GIO launch failed: %d", error->code); g_error_free(error); }
    g_object_unref(info);
    return ok;
}

namespace {
void tell(const QString& title, const QString& text = {}, std::function<void()> clicked = {})
{
    QMetaObject::invokeMethod(qApp, [=] {
        qWarning("Cannot open a file on a server");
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
            auto* const file = g_file_new_for_path(copy.path.toUtf8());
            char* const uri = g_file_get_uri(file);
            if (!launchUri(uri)) tell(say("没有能打开“%1”的程序").arg(name));
            g_free(uri);
            g_object_unref(file);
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
QByteArray fileUri(const QString& path)
{
    const auto raw = posix::native(path);
    if (!raw.startsWith('/')) return {};
    auto* file = g_file_new_for_path(raw);
    char* uri = g_file_get_uri(file);
    const QByteArray bytes(uri);
    g_free(uri);
    g_object_unref(file);
    return bytes;
}
bool openLocal(const QString& path)
{
    if (!QDir::isAbsolutePath(path) || !nativeExists(path)) return false;
    return launchUri(fileUri(path));
}
// 有程序能处理这种地址才算能打开。
bool openAddress(const QUrl& url)
{
    auto* const info = g_app_info_get_default_for_uri_scheme(url.scheme().toUtf8());
    if (!info) return false;
    g_object_unref(info);
    return launchUri(url.toEncoded(QUrl::FullyEncoded));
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
    if (command == u"file:///" || command == u"trash:/") {
        perform([command] { return launchUri(command.toUtf8()) || detached(u"kioclient"_s,{u"exec"_s,command}); },std::move(done));
        return;
    }
    static const QRegularExpression module(u"^(systemsettings|kcmshell6) (kcm_[a-zA-Z0-9_-]+)$"_s);
    const auto match = module.match(command);
    if (!match.hasMatch()) unsupported("shell::run");
    perform([match,command] { return match.hasMatch() && detached(match.captured(1),{match.captured(2)}); }, std::move(done));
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
        auto* ctx=launchContext();
        const auto ok=g_app_info_launch_uris(G_APP_INFO(info),list,ctx,nullptr);
        g_list_free(list);
        g_object_unref(ctx);
        g_object_unref(info);
        return bool(ok);
    },[](bool ok) {
        if (!ok) QMetaObject::invokeMethod(qApp,[]{
            if (auto* handler=qApp->property("linkError").value<QAction*>()) handler->trigger();
        },Qt::QueuedConnection);
    });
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
    for (const auto& name : {u"konsole"_s, u"kitty"_s, u"alacritty"_s, u"x-terminal-emulator"_s})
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
        if (QFileInfo(program).fileName() == u"konsole") args << u"--workdir"_s << folder;
        if (admin) {
            const auto name=QFileInfo(program).fileName();
            if (name==u"kitty") args << u"--"_s;
            else args << u"-e"_s;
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
