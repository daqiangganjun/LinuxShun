#include <gio/gio.h> // 先于 Qt，避开 signals 宏
#include <gio/gdesktopappinfo.h>
#include "OpenUri.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QStringList>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::opening {
const char* const privateKeys[] = {"QT_QUICK_CONTROLS_STYLE", "QT_QUICK_BACKEND", "QSG_RHI_BACKEND",
    "LINUXSHUN_APP_TEST", "LINUXSHUN_UPDATE_FEED", "LINUXSHUN_PREVIEW", "WS_PLUGIN_DIR", "WS_DATA_DIR",
    "WS_COMPONENTS_DIR", "WS_APP_DIR", "WS_LOCALE", "WS_THEME", "LINUXSHUN_BACKEND", "LINUXSHUN_DESKTOP", "LINUXSHUN_PROFILE_DIR", nullptr};
GAppLaunchContext* launchContext()
{
    auto* ctx = g_app_launch_context_new();
    for (auto* key = privateKeys; *key; ++key) g_app_launch_context_unsetenv(ctx, *key);
    return ctx;
}
QProcessEnvironment cleanEnvironment()
{
    auto env = QProcessEnvironment::systemEnvironment();
    for (auto* key = privateKeys; *key; ++key) env.remove(QString::fromLatin1(*key));
    return env;
}
QByteArray fileUri(const QByteArray& path)
{
    if (!path.startsWith('/')) return {};
    auto* file = g_file_new_for_path(path);
    char* uri = g_file_get_uri(file);
    const QByteArray bytes(uri);
    g_free(uri);
    g_object_unref(file);
    return bytes;
}
namespace {
// 不继承标准输入输出：插件和命令行的输出另有用途，不能留给打开的程序。
bool launch(GAppInfo* app, const QByteArray& uri)
{
    if (!app) return false;
    auto* list = uri.isEmpty() ? nullptr : g_list_append(nullptr, const_cast<char*>(uri.constData()));
    auto* ctx = launchContext();
    GError* error = nullptr;
    bool ok = false;
    if (G_IS_DESKTOP_APP_INFO(app)) {
        const int quiet = ::open("/dev/null", O_RDWR | O_CLOEXEC);
        ok = g_desktop_app_info_launch_uris_as_manager_with_fds(G_DESKTOP_APP_INFO(app), list, ctx, G_SPAWN_SEARCH_PATH,
            nullptr, nullptr, nullptr, nullptr, quiet, quiet, quiet, &error);
        if (quiet >= 0) ::close(quiet);
    } else ok = g_app_info_launch_uris(app, list, ctx, &error);
    if (error) {
        qWarning("GIO launch failed: %d", error->code);
        g_error_free(error);
    }
    g_list_free(list);
    g_object_unref(ctx);
    g_object_unref(app);
    // 由总线启动的应用要等消息发出，命令行随后就会退出。
    if (auto* bus = ok ? g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr) : nullptr) {
        g_dbus_connection_flush_sync(bus, nullptr, nullptr);
        g_object_unref(bus);
    }
    return ok;
}
}
bool openUri(const QByteArray& uri)
{
    const auto scheme = uri.left(uri.indexOf(':'));
    if (scheme.isEmpty()) return false;
    if (launch(g_app_info_get_default_for_uri_scheme(scheme), uri)) return true;
    if (scheme == "file") {
        auto* file = g_file_new_for_uri(uri);
        auto* app = g_file_query_default_handler(file, nullptr, nullptr);
        g_object_unref(file);
        return launch(app, uri);
    }
    if (scheme != "trash") return false;
    // 回收站没有本机路径，交给默认文件管理器。
    if (launch(g_app_info_get_default_for_type("inode/directory", true), uri)) return true;
    auto message = QDBusMessage::createMethodCall(u"org.freedesktop.FileManager1"_s, u"/org/freedesktop/FileManager1"_s,
        u"org.freedesktop.FileManager1"_s, u"ShowFolders"_s);
    message.setArguments({QStringList {QString::fromLatin1(uri)}, QString()});
    return QDBusConnection::sessionBus().call(message, QDBus::Block, 5000).type() == QDBusMessage::ReplyMessage;
}
bool launchEntry(const QByteArray& desktopFile)
{
    auto* app = g_desktop_app_info_new_from_filename(desktopFile);
    return app && launch(G_APP_INFO(app), {});
}
}
