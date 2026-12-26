#include <gio/gdesktopappinfo.h>
#include "DesktopSearch.h"
#include "TextUtil.h"
#include "Wtf8.h"
#include "desktop/Select.h"
#include "desktop/ShellControls.h"
#include <QFile>
#include <QDateTime>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QDirIterator>
#include <QCoreApplication>
#include <QThreadPool>
#include <QReadWriteLock>
#include <QPointer>
#include <QLocale>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
QReadWriteLock iconLock;
QHash<QString, QString> icons;
QHash<QString,QString> gameNames;
QHash<QString,QString> programs;
QString takeString(char* p)
{
    auto string = QString::fromUtf8(p);
    g_free(p);
    return string;
}
}

namespace desktop {
QStringList directories()
{
    return QStandardPaths::locateAll(QStandardPaths::ApplicationsLocation, QString(), QStandardPaths::LocateDirectory);
}

quint64 stamp(const QStringList& folders, bool children)
{
    size_t value = qHash(QLocale().name());
    for (const auto& path : folders) {
        value = qHashMulti(value, path, QFileInfo(path).lastModified().toMSecsSinceEpoch());
        if (children) {
            for (const auto& child : QDir(path).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
                value = qHashMulti(value, child.fileName(), child.lastModified().toMSecsSinceEpoch());
        }
    }
    return value;
}

AppList applications(const std::stop_token& stop)
{
    const auto locale = QLocale().name();
    GList* all = g_app_info_get_all();
    AppList apps;
    QHash<QString, QString> names, games, binaries;
    for (auto* node = all; node; node = node->next) {
        if (stop.stop_requested()) break;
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
        entry.prepare();
        for (const auto* key : {"Name", "Name[zh_CN]", "GenericName", "Name[ru]"}) {
            const auto alias = takeString(g_key_file_get_string(source.get(), "Desktop Entry", key, nullptr));
            if (!alias.isEmpty() && alias != entry.name && !entry.otherNames.contains(alias)) {
                entry.otherNames.append(alias);
                entry.otherNamesUtf8.push_back(alias.toUtf8().toStdString());
            }
        }
        entry.program = QFileInfo(QString::fromUtf8(g_app_info_get_executable(info))).fileName().toUtf8().toStdString();
        const auto id=entry.id.chopped(8);
        const auto binary=QString::fromStdString(entry.program);
        binaries[id]=binary;
        const auto categories=QString::fromUtf8(g_desktop_app_info_get_categories(item));
        if (categories.split(u';').contains(u"Game")) {
            games[id]=entry.id;
            games[binary]=entry.id;
        }
        names[entry.id] = takeString(g_desktop_app_info_get_string(item, "Icon"));
        apps.push_back(std::move(entry));
    }
    g_list_free_full(all, g_object_unref);
    QWriteLocker lock(&iconLock);
    icons.swap(names);
    programs.swap(binaries);
    gameNames.swap(games);
    return apps;
}

PlaceList settings(const std::stop_token& stop)
{
    PlaceList places;
    ws::desktop::get<ws::desktop::ShellControls>().settings(places,stop);
    if (stop.stop_requested()) return {};
    const auto add = [&](const QString& key, const QString& name, const QString& icon, const QString& command) {
        PlaceInfo place;
        place.key=key;
        place.name=name;
        place.icon=icon;
        place.command=command;
        place.kind=AppKind::Tool;
        places.push_back(std::move(place));
    };
    add(u"linuxshun/this-pc"_s, QCoreApplication::translate("ws::FavoritesSettings","此电脑"),u"computer"_s,u"file:///"_s);
    add(u"winshun/recycle-bin"_s, QCoreApplication::translate("ws::FavoritesSettings","回收站"),u"user-trash"_s,u"trash:/"_s);
    for (auto& place : places) place.prepare();
    return places;
}
}
bool inhibitDoubleTap(const QString& source,bool fullscreen,bool skipFull,bool skipGames,const QStringList& excluded)
{
    if (fullscreen && skipFull) return true;
    QReadLocker lock(&iconLock);
    const auto id=source.endsWith(u".desktop") ? source.chopped(8) : source;
    const auto program=programs.value(id);
    if (skipGames && (id.startsWith(u"steam_app_") || gameNames.contains(id)
        || (!program.isEmpty() && gameNames.contains(program)))) return true;
    for (const auto& name : {source,id,id.section(u'.',-1),program})
        if (!name.isEmpty() && excluded.contains(name,Qt::CaseInsensitive)) return true;
    return false;
}
QString desktopIcon(const QString& id)
{
    QReadLocker lock(&iconLock);
    return icons.value(id, u"application-x-executable"_s);
}
}
