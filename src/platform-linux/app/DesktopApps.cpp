#include <gio/gdesktopappinfo.h>
#include "DesktopSearch.h"
#include "TextUtil.h"
#include "Wtf8.h"
#include <QCollator>
#include <QDirIterator>
#include <QCoreApplication>
#include <QThreadPool>
#include <QReadWriteLock>
#include <QPointer>
#include <QLocale>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
#include "desktopNaming.inc"
#include "sameFolded.inc"
#include "splitWords.inc"
QString runKey(const QString& program, const QString& args) { return program + u'\n' + args; }
QReadWriteLock iconLock;
QHash<QString, QString> icons;
QString takeString(char* p)
{
    auto string = QString::fromUtf8(p);
    g_free(p);
    return string;
}
AppList installed(const QString& locale)
{
    GList* all = g_app_info_get_all();
    AppList apps;
    QHash<QString, QString> names;
    for (auto* node = all; node; node = node->next) {
        auto* info = G_APP_INFO(node->data);
        if (!G_IS_DESKTOP_APP_INFO(info) || !g_app_info_should_show(info)) continue;
        auto* item = G_DESKTOP_APP_INFO(info);
        AppInfo entry;
        entry.id = QString::fromUtf8(g_app_info_get_id(info));
        if (entry.id.isEmpty()) continue;
        entry.target = QString::fromUtf8(g_desktop_app_info_get_filename(item));
        std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)> source(g_key_file_new(), g_key_file_unref);
        if (!g_key_file_load_from_file(source.get(), g_desktop_app_info_get_filename(item),
                G_KEY_FILE_KEEP_TRANSLATIONS, nullptr)) continue;
        const auto local = takeString(g_key_file_get_locale_string(source.get(), "Desktop Entry", "Name",
            locale.toUtf8().constData(), nullptr));
        entry.name = local.isEmpty() ? QString::fromUtf8(g_app_info_get_display_name(info)) : local;
        for (const auto* key : {"Name", "Name[zh_CN]", "GenericName", "Name[ru]"}) {
            const auto alias = takeString(g_key_file_get_string(source.get(), "Desktop Entry", key, nullptr));
            if (!alias.isEmpty() && alias != entry.name) entry.otherNamesUtf8.push_back(alias.toUtf8().toStdString());
        }
        entry.program = QFileInfo(QString::fromUtf8(g_app_info_get_executable(info))).fileName().toUtf8().toStdString();
        entry.nameUtf8 = entry.name.toUtf8().toStdString();
        names[entry.id] = takeString(g_desktop_app_info_get_string(item, "Icon"));
        apps.push_back(std::move(entry));
    }
    g_list_free_full(all, g_object_unref);
    QWriteLocker lock(&iconLock);
    icons.swap(names);
    return apps;
}

}
#include "prepareName.inc"
#include "giveName.inc"
#include "overlayApps.inc"

namespace {
UserApps configured;
quint64 generation = 0;
AppList programs(const UserApps& user)
{
    AppList result;
    QSet<QString> seen;
    auto add = [&](const QFileInfo& file) {
        if (!file.isFile() || !file.isExecutable() || file.isSymLink() || seen.contains(file.filePath())) return;
        seen.insert(file.filePath());
        AppInfo app;
        app.name = file.fileName();
        app.target = app.id = file.filePath();
        app.portable = true;
        app.nameUtf8 = app.name.toUtf8().toStdString();
        result.push_back(std::move(app));
    };
    for (auto& folder : user.folders) {
        if (!folder.startsWith(u'/')) continue;
        QDirIterator it(folder, QDir::Files | QDir::Executable | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) add(it.nextFileInfo());
    }
    return result;
}
}
void configureDesktopApps(AppCatalog* catalog, const UserApps& user)
{
    configured = user;
    loadDesktopApps(catalog);
}
void loadDesktopApps(AppCatalog* catalog)
{
    const auto ticket = ++generation;
    const auto locale = QLocale().name();
    QThreadPool::globalInstance()->start([owner = QPointer(catalog), locale, user = configured, ticket] {
        try {
            auto desktop = installed(locale);
            auto extra = std::make_shared<AppList>(programs(user));
            auto apps = std::make_shared<AppList>(withUserApps(desktop, *extra, user));
            QMetaObject::invokeMethod(qApp, [owner, apps, extra, ticket] {
                if (owner && generation == ticket) {
                    owner->setPrograms(extra);
                    qInfo("Desktop catalog: %zu apps", apps->size());
                    owner->setApps(apps);
                }
            }, Qt::QueuedConnection);
        } catch (...) { qWarning("Desktop catalog enumeration failed"); }
    });
}
QString desktopIcon(const QString& id)
{
    QReadLocker lock(&iconLock);
    return icons.value(id, u"application-x-executable"_s);
}
}
