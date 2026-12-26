#include "Desktop.h"
#include "Runner.h"
#include "Tools.h"
#include "DesktopSearch.h"
#include "FilePreview.h"
#include "BackgroundStatus.h"
#include "MissingFiles.h"
#include "DropPie.h"
#include "HealthMonitor.h"
#include "LayerFocus.h"
#include "clipboard/WinV.h"
#include "clipboard/Restore.h"
#include "../packaging/Session.h"
#include "../integration/Bridge.h"
#include "platform/NetworkNotifier.h"
#include "Login.h"
#include "Mounted.h"
#include "ShareOpen.h"
#include "AiSettings.h"
#include "McpTools.h"
#include "FavoritesSettings.h"
#include "UserAppsSettings.h"
#include "UiLanguage.h"
#include "TrayAction.h"
#include <QDBusServiceWatcher>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyleHints>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
QString autostartPath()
{
    if (package::installed())
        return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
            + u"/linuxshun/login-"_s + instanceId() + u".conf"_s;
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + u"/autostart/"_s + instanceId() + u".desktop"_s;
}

QString quoteExec(QString text)
{
    text.replace(u'%', u"%%"_s);
    for (const auto c : {u'\\', u'"', u'`', u'$'})
        text.replace(c, u'\\' + QString(c));
    return u'"' + text.replace(u'\\', u"\\\\"_s) + u'"';
}

}

bool writeAutostart(bool on)
{
    const auto path = autostartPath();
    if (QFileInfo(path).isSymLink()) return false;
    if (!on) return !QFileInfo::exists(path) || QFile::remove(path);
    if (!QDir().mkpath(QFileInfo(path).path())) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (package::installed()) {
        const auto bytes = Settings::profile().toUtf8();
        return file.write(bytes) == bytes.size() && file.commit();
    }
    auto cmd = quoteExec(QCoreApplication::applicationFilePath()) + u" --background"_s;
    if (!Settings::profile().isEmpty()) cmd += u" --profile "_s + quoteExec(Settings::profile());
    if (cmd.contains(u'\n') || cmd.contains(u'\r')) return false;
    const auto bytes = (u"[Desktop Entry]\nType=Application\nName=LinuxShun\nExec="_s + cmd + u"\nTerminal=false\n"_s).toUtf8();
    return file.write(bytes) == bytes.size() && file.commit();
}
bool autostart::isEnabled() { return QFileInfo(autostartPath()).isFile(); }
std::optional<bool> autostart::lastRead() { return autostart::isEnabled(); }
void App::setAutostart(bool on)
{
    if (!writeAutostart(on)) {
        qWarning("Cannot change XDG autostart entry");
        showDesktopError(tr("无法写入自动启动项，请检查配置目录的权限。"));
    }
    if (m_settingsEditor) m_settingsEditor->refreshAutostart();
}

bool App::openHistory()
{
    const auto open=[this] {
        return profile::safeHistory(m_clipStore->folder()) && m_clipStore->open(QDateTime::currentMSecsSinceEpoch());
    };
    if (open()) { cliprestore::opened(); return true; }
    m_clipStore->close();
    if (cliprestore::rollback(Settings::dataDir()) && open()) return true;
    QTimer::singleShot(0, this, [this] {
        m_messages->showNotification(tr("剪贴板历史不可用"), tr("请检查数据库、目录权限和附件归属。搜索仍可使用。"));
    });
    return false;
}


void App::attachDesktop()
{
    // 截图进程在标准错误里报告取帧耗时，偏慢时记进诊断。启动它的对象按需创建，见到时再挂接。
    connect(m_pluginHost.get(), &plugin::Host::stateChanged, this, [this] {
        for (auto* runner : m_pluginHost->findChildren<plugin::Runner*>()) {
            if (runner->property("watched").toBool()) continue;
            runner->setProperty("watched", true);
            connect(runner, &plugin::Runner::stderrLine, this, [this](std::uint64_t, const QString& text) {
                if (text.startsWith(u"Capture latency ")) {
                    const auto grab = QJsonDocument::fromJson(text.mid(16).toUtf8()).object().value(u"grab"_s).toDouble();
                    if (grab > 200) m_desktop->note("capture-grab-slow-ms", int(grab));
                } else if (text.startsWith(u"Capture watchdog cancelled")) m_desktop->note("capture-watchdog-cancelled", 1);
                else if (text == u"Gesture pointer sample was late") m_desktop->note("gesture-pointer-late", 1);
            });
        }
    });
    integration::attach(this, &m_settingsReload, m_desktop.get(), &m_settings, m_apps.get(), m_history.get(), m_favorites.get(),
        [this]() -> QQmlEngine* { if (!m_qml && !createWindow()) return nullptr; return m_qml.get(); },
        [this](const QString& command) { handleCommand(command); }, m_pluginHost.get(), m_index.get(), m_places.get(),
        [this](const std::function<void(Settings&)>& change) {
            change(m_settings);
            m_settings.save();
            applySettings(false);
            if (m_settingsEditor) m_settingsEditor->setSettings(m_settings);
        },
        [this] { if (m_launcher) m_launcher->markHistoryDirty(); });
    m_launcher->setTextCopier([this](const QString& text){
        if (QGuiApplication::focusWindow()) return shell::copyText(text);
        if (!m_clipboard || !m_clipWatcher || !m_clipWatcher->running()) {
            showDesktopError(tr("系统剪贴板不可用，请检查 Wayland 数据控制支持。"));
            return;
        }
        m_clipboard->confirmedCopy([this,text] {
            m_clipboard->copyText(text,!m_clipWatcher->consumeIgnore() && m_settings.clipboard && !m_clipboardPaused);
        },[](bool ok){if (!ok) showDesktopError(tr("未能写入系统剪贴板，请重试。"));});
    });
    package::listen(this, &m_settings, m_index.get(), [this] { return prepareToQuit(); });
    auto& d = *m_desktop;
    auto* linkError = new QAction(qApp);
    qApp->setProperty("linkError", QVariant::fromValue(linkError));
    qApp->setProperty("offerAction", QVariant::fromValue(std::make_shared<OfferAction>(
        [this](const QString& title, const QString& text, std::function<void()> clicked) { m_messages->showNotification(title, text, std::move(clicked), u"folder-remote"_s); })));
    connect(linkError, &QAction::triggered, this, [] { showDesktopError(tr("无法打开链接，请检查地址和默认浏览器。")); });
    connect(m_index.get(), &IndexService::stateChanged, this, &App::showTrayMenu);
    connect(m_index.get(), &IndexService::stateChanged, this, &App::refreshIndexStatus);
    connect(m_index.get(), &IndexService::activityChanged, this, &App::refreshIndexStatus);
    connect(m_index.get(), &IndexService::foldersChanged, this, &App::refreshIndexStatus);
    connect(m_index.get(), &IndexService::sharesChanged, this, &App::refreshShareStatuses);
    m_network = std::make_unique<NetworkNotifier>([index = QPointer(m_index.get())] {
        if (!index) return;
        net::retryLogins();
        index->shares().networkChanged();
        // 已挂载但刚才没有应答的网络目录，换了网络后马上再试。
        if (!mounted::awayRoots().empty()) QMetaObject::invokeMethod(index.data(), &IndexService::refreshVolumes, Qt::QueuedConnection);
    });
    auto* shareCounts = new QTimer(this);
    shareCounts->setInterval(1000); // 首次读取时设置页上的条数
    connect(shareCounts, &QTimer::timeout, this, [this] { if (settingsShown() && !m_desktop->stopping) refreshShareStatuses(); });
    shareCounts->start();
    setupTray();
    connect(qApp->styleHints(),&QStyleHints::colorSchemeChanged,this,&App::refreshTrayBadge,Qt::QueuedConnection);
    d.note("startup",0);
    auto* idle=new QTimer(this);
    idle->setInterval(5000);
    connect(idle,&QTimer::timeout,this,[this,trimmed=quint64(0)]() mutable {
        const auto since=qApp->property("desktopIdleSince").toULongLong();
        if (!since || since==trimmed || steadyMs()<since+20000 || m_desktop->stopping
            || !m_index || m_index->isRefreshing() || m_index->readingContent() || launcherShown() || settingsShown()
            || (m_clipWindow && m_clipWindow->isVisible())) return;
        trimmed=since;
        giveMemoryBack();
    });
    idle->start();
    connect(m_index.get(),&IndexService::stateChanged,this,[this]{
        if (m_index) m_desktop->note("index-state",int(m_index->state()));
    });
    m_updater->afterStart();
    // 只有已拿到本配置单实例锁的进程才回收自己的动作。
    auto unregister = [](int id) {
        auto message = QDBusMessage::createMethodCall(u"org.kde.kglobalaccel"_s, u"/kglobalaccel"_s, u"org.kde.KGlobalAccel"_s, u"unregister"_s);
        message << instanceId() << u"open%1"_s.arg(id);
        QDBusConnection::sessionBus().send(message);
    };
    if (KGlobalAccel::isComponentActive(instanceId()) || !KGlobalAccel::self()->globalShortcut(instanceId(),u"open4"_s).isEmpty()) {
        for (int id = 1; id <= 5; ++id) unregister(id);
        for (int id = 200; id < 432; ++id) unregister(id);
        for (int id = 100; id < 132; ++id) unregister(id);
    }
    auto* watcher = new QDBusServiceWatcher(u"org.kde.kglobalaccel"_s, QDBusConnection::sessionBus(),
        QDBusServiceWatcher::WatchForOwnerChange, this);
    watcher->addWatchedService(u"org.kde.plasmashell"_s);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString& name, const QString&, const QString& owner) {
        if (m_desktop->stopping) return;
        m_desktop->retry.setProperty("winVAttempts",0);
        if (name==u"org.kde.plasmashell") {
            if (!owner.isEmpty()) QTimer::singleShot(200,this,[this] {
                if (!m_desktop->stopping && !recordingHotkey()) applyHotkey();
            });
            return;
        }
        if (m_desktop->stopping) return;
        m_desktop->taps.reset();
        if (owner.isEmpty()) return;
        QTimer::singleShot(150, this, [this] {
            if (m_desktop->stopping) return;
            for (int key : m_desktop->shortcuts.keys()) m_desktop->unbind(key);
            applyRecordingHotkey();
        });
    });
    d.retry.setInterval(1500);
    connect(&d.retry, &QTimer::timeout, this, [this] {
        if (recordingHotkey() || m_desktop->stopping) return;
        if (m_pluginKeyRelay && m_pluginKeyRelay->needsRetry() && m_pluginKeyRelay->retry()) { applyCommandHotkeys(); syncCaptureKeys(true); }
        const int tries=m_desktop->retry.property("winVAttempts").toInt();
        if (m_winVState==u"failed" && tries<6) {
            m_desktop->retry.setProperty("winVAttempts",tries+1);
            applyHotkey();
            return;
        }
        if (std::ranges::any_of(m_desktop->errors, [](const auto& error) { return !error.isEmpty(); })) applyHotkey();
    });
    connect(KGlobalAccel::self(), &KGlobalAccel::globalShortcutChanged, this, [this](QAction* action, const QKeySequence&) {
        if (!m_desktop->stopping && m_desktop->shortcuts.values().contains(action))
            QTimer::singleShot(0, this, [this] { if (!m_desktop->stopping && !recordingHotkey()) applyHotkey(); });
    });
    d.retry.start();
}

void App::startWriter()
{
    beginSettingsWrites(this, [this](const QString& failed) {
        if (failed.isEmpty()) {
            if (m_settingsWindow) m_settingsWindow->setProperty("linuxWriteError", QString());
            return;
        }
        m_desktop->note("ini-write-error",1);
        const auto problem = tr("设置未保存，请检查配置目录权限、剩余空间或文件锁。");
        if (m_settingsWindow) m_settingsWindow->setProperty("linuxWriteError", problem);
        showDesktopError(problem);
    });
}

void Desktop::cancelTranslations()
{
    for (const auto& job : std::as_const(translations)) job->store(true);
    translations.clear();
    const auto pending=std::exchange(translatorCalls,{});
    for (const auto& cancel : pending) cancel();
}

bool App::prepareToQuit()
{
    if (m_desktop->stopping) return true;
    m_desktop->stopping = true;
    if (winv::giveBack(m_desktop.get())) return true;
    m_desktop->stopping = false;
    showDesktopError(tr("无法归还 Meta+V，请检查 KDE 快捷键服务和当前绑定后重试。"));
    return false;
}

void App::resetDesktop()
{
    m_desktop->stopping = true;
    integration::detachDialogs(); // 搜索条的引擎和界面要先于索引和 QML 引擎撤掉
    if (m_index) disconnect(m_index.get(), nullptr, this, nullptr);
    m_desktop->cancelTranslations();
    if (m_pluginHost) m_pluginHost->shutdown(true);
    disconnect(m_desktop->focus);
    for (int id : m_desktop->shortcuts.keys()) m_desktop->unbind(id);
    if (m_settingsQml) m_settingsQml->setIncubationController(nullptr);
    delete m_settingsWindow;
    m_settingsQml.reset();
    delete m_clipWindow.data();
    m_clipQml.reset();
    delete m_dropPieWindow.data();
    delete m_dropPie.data();
    m_qml.reset();
    m_standalonePreview.reset();
    m_preview.reset();
    m_health.reset();
    m_background.reset();
    m_updater.reset();
    qApp->setProperty("notifier", {});
    m_desktop->tray.reset();
    m_desktop->menu = nullptr;
    m_launcher.reset();
    m_switches.reset();
    m_switchPlugin.reset();
    m_pluginHost.reset();
    m_pluginTools.reset();
    m_mcpEngine.reset();
    m_mcpContentEngine.reset();
    m_pluginKeyRelay.reset();
    m_engine.reset();
    m_desktop->index.close(std::move(m_index));
    m_missingFiles.reset();
    m_clipboard.reset();
    finishSettingsWrites();
}
}
