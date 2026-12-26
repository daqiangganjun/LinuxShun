#pragma once
#include "App.h"
#include "Host.h"
#include "platform/PluginHotkeys.h"
#include "AppCatalog.h"
#include "BackupFiles.h"
#include "ClipBackupFiles.h"
#include "SettingsSync.h"
#include "SeasonalTheme.h"
#include "UiSize.h"
#include "UiLanguage.h"
#include "HeldFile.h"
#include "LinuxShunUri.h"
#include "ProxyAddress.h"
#include "platform/Http.h"
#include "platform/HotkeyText.h"
#include "PluginSettings.h"
#include "PluginUiManager.h"
#include "PluginUpdates.h"
#include "FavoritesSettings.h"
#include "UserAppsSettings.h"
#include <QStyleHints>
#include "Backup.h"
#include "Clipboard.h"
#include "Favorites.h"
#include "FileIconProvider.h"
#include "History.h"
#include "IndexService.h"
#include "IndexDesktop.h"
#include "Launcher.h"
#include "Phosphor.h"
#include "Placement.h"
#include "SettingsEditor.h"
#include "ShortcutAgain.h"
#include "SystemCatalog.h"
#include "SystemTheme.h"
#include "SwitchPlugin.h"
namespace ws { bool localSendNeedsUpdate(const plugin::Catalog&); }
#include "UiFont.h"
#include "Updater.h"
#include "WindowFrame.h"
#include "platform/IniStore.h"
#include "platform/Shell.h"
#include "Unsupported.h"
#include <QAction>
#include <QApplication>
#include <QDir>
#include "ModifierInput.h"
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QScreen>
#include <QThreadPool>
#include <KStatusNotifierItem>
#include <LayerShellQt/Window>
#include <chrono>

namespace ws {
QList<std::pair<QString, QString>> favoriteKeywords(const Favorites& favorites);
constexpr QLatin1StringView kCommandKeysOwner(":commands");
const plugin::Command* commandOf(const plugin::Catalog&,const QString&,const QString&);
QString shortcutRuns(const plugin::Catalog&,const QString&,const QString&);
struct Desktop {
    IndexDesktop index;
    QList<QByteArray> events;
    void note(const char* name,int value);
    QHash<QString, std::shared_ptr<std::atomic<bool>>> translations;
    QHash<QString,std::function<void()>> translatorCalls;
    void cancelTranslations();
    std::unique_ptr<KStatusNotifierItem> tray;
    QMenu* menu = nullptr;
    QHash<int, QAction*> shortcuts;
    QHash<int, QString> errors;
    QHash<int, QString> registered;
    std::unique_ptr<ModifierInput> taps, clipTaps;
    quint64 firstPress = 0;
    QTimer retry;
    quint64 revealSerial = 0;
    quint64 lastAction = 0;
    QList<qint64> latency;
    bool trayVisible() const { return bool(tray); }
    void showNotification(const QString&, const QString&, std::function<void()> = {}, const QString& icon = QStringLiteral("system-software-update"));
    QJsonObject bindFavorites(const QStringList&, std::function<void(int)>);
    bool stopping = false;
    QMetaObject::Connection focus;
    ~Desktop();
    bool bind(int id, const QString& value, std::function<void()> action);
    static bool taken(const QString& chord); // 被别的程序或动作占用
    void unbind(int id);
};
QString statePath();
QString rendererName();
QString instanceId();
// 占用某个快捷键的系统动作（桌面所知），own 表示是本程序自己的。
struct ShortcutHolder { QString component, name; bool own = false; };
ShortcutHolder shortcutHolder(const QString& keys);
std::uint64_t steadyMs();
QScreen* activeOutput();
void setWindowIcon();
void launchTest(App*);
void presentMenu(App*, Desktop*, const std::vector<shell::MenuItem>&, std::function<void(int)>);
void installSession(App*);
void applyLayer(QQuickWindow* window, bool pinned);
bool writeAutostart(bool enabled);
void showDesktopError(const QString& text);
void beginSettingsWrites(QObject* owner, std::function<void(QString)> failed);
void finishSettingsWrites();
bool isolatedTest();
}
