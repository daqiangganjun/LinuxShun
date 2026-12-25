#include "Desktop.h"
#include "../../plugin/Runner.h"
#include "Tools.h"
#include <QPainter>
#include <QPainterPath>
namespace ws::monologo {
#include "../brand/MonoLogo.inc"
} // namespace ws::monologo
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
#include <QPainter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStyleHints>

using namespace Qt::StringLiterals;
namespace ws {
void showDesktopError(const QString& message)
{
    qWarning("Desktop operation failed");
    if (auto* item = qApp->property("notifier").value<KStatusNotifierItem*>())
        item->showMessage(QObject::tr("LinuxShun"), message, QString());
}
namespace {
QString autostartPath()
{
    if (package::installed())
        return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
            + u"/WinShun/login-"_s + instanceId() + u".conf"_s;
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

QIcon menuIcon(const QString& symbol)
{
    const auto glyph = phosphor::resolve(symbol);
    if (!glyph) return {};
    QPixmap image(40, 40);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QFont font(glyph->family);
    font.setPixelSize(36);
    painter.setFont(font);
    painter.setPen(qApp->palette().color(QPalette::Text));
    painter.drawText(image.rect(), Qt::AlignCenter, glyph->text);
    return QIcon(image);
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

Desktop::~Desktop()
{
    for (int id : shortcuts.keys()) unbind(id);
}

ShortcutHolder shortcutHolder(const QString& keys)
{
    const auto key = QKeySequence::fromString(QString(keys).replace(u"Win+"_s, u"Meta+"_s), QKeySequence::PortableText);
    if (key.isEmpty()) return {};
    for (const auto& info : KGlobalAccel::globalShortcutsByKey(key))
        return {info.componentFriendlyName(), info.friendlyName(), info.componentUniqueName() == instanceId()};
    return {};
}

void Desktop::unbind(int id)
{
    if (id==6) { winv::detach(*this); return; }
    if (auto* action = shortcuts.take(id)) {
        KGlobalAccel::self()->removeAllShortcuts(action);
        delete action;
    }
}
bool Desktop::bind(int id, const QString& value, std::function<void()> callback)
{
    if (value.isEmpty()) {
        unbind(id);
        registered.remove(id);
        return true;
    }
    const QKeySequence key = value == u"Control" ? QKeySequence(Qt::Key_Control)
        : value == u"Alt" ? QKeySequence(Qt::Key_Alt)
        : value == u"Shift" ? QKeySequence(Qt::Key_Shift)
        : QKeySequence::fromString(QString(value).replace(u"Win+"_s, u"Meta+"_s), QKeySequence::PortableText);
    if (key.count() != 1 || key[0].key() == Qt::Key_unknown) return false;
    if (key==QKeySequence(Qt::CTRL|Qt::Key_V) || key==QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::Key_V)
        || key==QKeySequence(Qt::SHIFT|Qt::Key_Insert) || (id!=6 && key==QKeySequence(Qt::META|Qt::Key_V))) {
        qWarning("Reserved paste or clipboard shortcut");
        return false;
    }
    auto* service = KGlobalAccel::self();
    auto* previous = shortcuts.value(id);
    const auto name = u"open%1"_s.arg(id);
    const auto matches = [&](const QList<QKeySequence>& assigned) {
        if (assigned.isEmpty() || assigned.first().isEmpty()) return false;
        if (assigned.first() == key) return true;
        return (id == 4 || id == 8) && assigned.first()[0].toCombined() ==
            (value == u"Control" ? Qt::ControlModifier : value == u"Shift" ? Qt::ShiftModifier : Qt::AltModifier);
    };
    if (previous && previous->data().value<QKeySequence>() == key
        && matches(service->globalShortcut(instanceId(), name))) return true;
    if (!KGlobalAccel::isGlobalShortcutAvailable(key, instanceId()) && !matches(service->globalShortcut(instanceId(), name))) {
        if (isolatedTest()) qInfo("Shortcut conflict on action %d", id);
        return false;
    }
    for (const auto* action : std::as_const(shortcuts))
        if (action != previous && action->data().value<QKeySequence>() == key) return false;
    auto* action = previous ? previous : new QAction;
    if (!previous) {
        action->setObjectName(name);
        action->setProperty("componentName", instanceId());
        action->setProperty("componentDisplayName", u"LinuxShun"_s);
        action->setText(id == 5 || id == 6 ? u"剪贴板历史"_s : id == 7 ? u"粘贴为纯文本"_s : id >= 400 ? u"插件快捷键 %1"_s.arg(id-399) : id >= 200 ? u"剪贴板条目"_s : id >= 100 ? u"收藏 %1"_s.arg(id-99) : id == 4 ? u"双击修饰键"_s
            : id == 3 ? u"设置"_s : id == 2 ? u"搜索面板"_s : u"打开 LinuxShun"_s);
        QObject::connect(action, &QAction::triggered, action, std::move(callback));
    }
    const auto old = previous ? previous->data().value<QKeySequence>() : QKeySequence();
    if (!service->setShortcut(action, {key}, KGlobalAccel::NoAutoloading) || !matches(service->globalShortcut(instanceId(), name))) {
        if (previous) {
            if (KGlobalAccel::isGlobalShortcutAvailable(old, instanceId()))
                service->setShortcut(action, {old}, KGlobalAccel::NoAutoloading);
        } else {
            service->removeAllShortcuts(action);
            delete action;
        }
        return false;
    }
    action->setData(key);
    if (id < 100) registered.insert(id, value);
    shortcuts.insert(id, action);
    return true;
}

void SettingsEditor::refreshNumberKeys()
{
    const auto note = [this](const QString& keys) -> QString {
        if (keys != u"ctrl" && keys != u"alt") return {};
        if (!property("globalHotkeysAvailable").toBool()) return tr("当前会话无法检查全局快捷键");
        const auto prefix = keys == u"ctrl" ? u"Ctrl+"_s : u"Alt+"_s;
        QStringList held;
        for (int i = 1; i <= 9; ++i) {
            const auto name = prefix + QString::number(i);
            if (!KGlobalAccel::isGlobalShortcutAvailable(QKeySequence(name))) held << name;
        }
        return held.isEmpty() ? QString() : tr("%1 已用作全局快捷键，无法在这里选行。").arg(held.join(u"、"_s));
    };
    auto launcher = note(m_settings.numberKeys);
    auto clipboard = m_settings.clipboardNumberKeys == m_settings.numberKeys ? launcher : note(m_settings.clipboardNumberKeys);
    if (launcher != m_numberKeysNote || clipboard != m_clipboardNumberKeysNote) {
        m_numberKeysNote = launcher;
        m_clipboardNumberKeysNote = clipboard;
        emit numberKeysNoteChanged();
    }
}
void SettingsEditor::refreshDoubleCtrlClash()
{
    if (!property("globalHotkeysAvailable").toBool()) { unsupported("SettingsEditor::refreshDoubleCtrlClash"); return; }
    // 实际占用以 App 注册 KGlobalAccel 的结果为准。
    if (m_window && m_window->isVisible()) emit doubleCtrlClashChanged();
}

void App::initHotkeys()
{
    unsigned reserved = 0;
    const auto prefix = m_settings.numberKeys == u"ctrl" ? u"Ctrl+"_s : u"Alt+"_s;
    for (const auto* action : std::as_const(m_desktop->shortcuts)) {
        const auto chord = action->data().value<QKeySequence>().toString();
        if (chord.startsWith(prefix) && chord.size() == prefix.size()+1 && chord.back().isDigit())
            reserved |= (1u << chord.back().digitValue());
    }
    m_launcher->setNumberKeysLeft(reserved);
    auto& desktop = *m_desktop;
    const auto bare = m_settings.doubleTapKey == u"alt" ? u"Alt"_s : m_settings.doubleTapKey == u"shift" ? u"Shift"_s : u"Control"_s;
    auto key = m_settings.doubleCtrl ? bare : QString();
    const auto listen = [&] {
        if (key.isEmpty() || (desktop.taps && desktop.taps->matches(key))) return;
        desktop.taps = std::make_unique<ModifierInput>(key, [this](quint64 first, quint64 released) {
            m_desktop->firstPress = first;
            m_desktop->lastAction = released;
            if (isolatedTest()) {
                setProperty("tapDuringIndex",m_index && m_index->isRefreshing());
                qInfo() << "Double tap at" << steadyMs();
            }
            onDoubleCtrl();
            m_desktop->lastAction = 0;
        });
    };
    listen();
    auto activate = [this] { if (m_desktop->taps) m_desktop->taps->action(); };
    if (desktop.bind(4, key, activate)) {
        desktop.errors.remove(4);
    } else {
        const auto message = hotkeyTakenMessage(bare);
        if (!settingsShown() && desktop.errors.value(4) != message) showDesktopError(message);
        desktop.errors[4] = message;
        const auto prior = desktop.registered.value(4);
        if (prior != key && !prior.isEmpty() && desktop.bind(4, prior, activate)) {
            key = prior;
            m_settings.doubleTapKey = key == u"Control" ? u"ctrl"_s : key.toLower();
            m_settings.save();
            if (m_settingsEditor) m_settingsEditor->setSettings(m_settings);
        }
    }
    if (key.isEmpty() || !desktop.shortcuts.contains(4)) desktop.taps.reset();
    else listen();
    const auto pieKey=m_settings.dropPie && !recordingHotkey() ? m_settings.dropPieHotkey : QString();
    const auto pieError=desktop.bind(10,pieKey,[this]{showDropPie();}) ? QString() : hotkeyTakenMessage(pieKey);
    if (m_settingsEditor) m_settingsEditor->setDropPieHotkeyError(pieError);
    if (!pieError.isEmpty() && desktop.errors.value(10)!=pieError) showDesktopError(pieError);
    desktop.errors[10]=pieError;
    const auto clipTap=m_settings.clipboardTapKey();
    const auto family=tapkey::family(clipTap);
    const auto clipKey=family==u"ctrl" ? u"Control"_s : family==u"alt" ? u"Alt"_s : family==u"shift" ? u"Shift"_s : QString();
    if (desktop.bind(8,m_settings.clipboard && !recordingHotkey() ? clipKey : QString(),[this]{
        if (m_desktop->clipTaps) m_desktop->clipTaps->action();
    })) {
        desktop.errors.remove(8);
        if (!desktop.shortcuts.contains(8)) desktop.clipTaps.reset();
        else if (!desktop.clipTaps || !desktop.clipTaps->matches(clipKey))
            desktop.clipTaps=std::make_unique<ModifierInput>(clipKey,[this](quint64 first,quint64){
                if (!paste::screenLocked() && !inhibitDoubleTap(paste::source(),paste::fullscreen(),
                    m_settings.doubleCtrlPauseInFullScreen,m_settings.doubleCtrlPauseInGames,m_settings.doubleCtrlExcludedApps))
                    toggleClipboard(first);
            });
    } else {
        const auto problem=hotkeyTakenMessage(clipKey);
        if (desktop.errors.value(8)!=problem) showDesktopError(problem);
        desktop.errors[8]=problem;
    }
}

class ActionNotification final : public QObject {
    Q_OBJECT
public:
    explicit ActionNotification(QObject* parent, const QString& title, const QString& body, const QString& icon, std::function<void()> action)
        : QObject(parent), callback(std::move(action))
    {
        auto bus = QDBusConnection::sessionBus();
        const QString service = u"org.freedesktop.Notifications"_s;
        const QString path = u"/org/freedesktop/Notifications"_s;
        bus.connect(service, path, service, u"ActionInvoked"_s, this, SLOT(invoked(uint,QString)));
        bus.connect(service, path, service, u"NotificationClosed"_s, this, SLOT(closed(uint,uint)));
        auto request = QDBusMessage::createMethodCall(service, path, service, u"Notify"_s);
        request << QGuiApplication::applicationDisplayName() << 0u << icon << title << body
            << QStringList{u"default"_s, tr("查看")} << QVariantMap{} << -1;
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
            QDBusPendingReply<uint> reply = *call;
            if (reply.isError()) { qWarning("Desktop notification failed"); deleteLater(); }
            else id = reply.value();
        });
    }
private slots:
    void invoked(uint entry, const QString& key)
    {
        if (id && id == entry && key == u"default") { id = 0; callback(); deleteLater(); }
    }
    void closed(uint entry, uint) { if (id == entry) deleteLater(); }
private:
    uint id = 0;
    std::function<void()> callback;
};

void Desktop::showNotification(const QString& title, const QString& message, std::function<void()> clicked, const QString& icon)
{
    if (!tray) { qWarning("No tray available for notification"); return; }
    if (clicked) new ActionNotification(tray.get(), title, message, icon, std::move(clicked));
    else tray->showMessage(title, message, QString());
}
QJsonObject Desktop::bindFavorites(const QStringList& keys, std::function<void(int)> fire)
{
    for (int id : shortcuts.keys()) if (id >= 100 && id < 132) unbind(id);
    QJsonObject failed;
    int slot = 0;
    for (const auto& chord : keys) {
        if (bind(100 + slot, chord, [slot, fire] { fire(slot); })) ++slot;
        else failed.insert(chord, 1);
    }
    return failed;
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


void presentMenu(App* owner, Desktop* desktop, const std::vector<shell::MenuItem>& rows, std::function<void(int)> selected)
{
    auto* menu = desktop->menu;
    qDeleteAll(menu->findChildren<QMenu*>(Qt::FindDirectChildrenOnly));
    menu->clear();
    const auto fill = [&](QMenu* menu, const std::vector<shell::MenuItem>& entries, auto& self) -> void {
    for (const auto& row : entries) {
        if (row.text.isEmpty()) { menu->addSeparator(); continue; }
        if (!row.children.empty()) {
            auto* sub = menu->addMenu(menuIcon(row.glyph), row.text);
            sub->setEnabled(row.enabled);
            self(sub, row.children, self);
            continue;
        }
        auto* action = menu->addAction(menuIcon(row.glyph), row.text);
        action->setEnabled(row.enabled);
        if (row.glyph == u"\uE7E8" || row.glyph == u"\uE769" || row.checked) {
            action->setCheckable(true);
            action->setChecked(row.checked);
        }
        if (row.isDefault) menu->setDefaultAction(action);
        QObject::connect(action, &QAction::triggered, owner, [selected, id=row.id] { selected(id); });
    }
    };
    fill(menu, rows, fill);
}

void App::refreshTrayBadge()
{
    if (!m_desktop->tray) return;
    const bool badge = m_updater->badge() || (m_pluginUpdates && m_pluginUpdates->count() > 0);
    const auto color=qApp->palette().color(QPalette::WindowText);
    auto pixmap=m_settings.taskbarIcon==u"mono" ? QPixmap::fromImage(monologo::image(64,color))
                                              : qApp->windowIcon().pixmap(64,64);
    if (badge) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(QColor(220, 52, 59));
        painter.drawEllipse(QRect(42, 2, 20, 20));
    }
    m_desktop->tray->setIconByPixmap(QIcon(pixmap));
    m_desktop->tray->setToolTipTitle(tr("LinuxShun") + (m_updater->badge() ? u" "_s + m_updater->availableVersion() : QString()));
    showTrayMenu();
}

void App::syncCaptureKeys(bool refresh)
{
    updateScreenshotPlugin();
    if (!m_pluginKeyRelay || !m_pluginHost) return;
    if (refresh) {
        for (const auto& entry : m_pluginHost->catalog().entries())
            if (entry.id!=u"winshun.capture" && entry.manifest && entry.manifest->resident()
                    && m_pluginHost->catalog().enabled(entry.id))
                m_pluginHost->notify(entry.id,u"hotkeysInvalidated"_s,{},false);
    }
    if (!screenshotPluginOn()) return;
    const auto errors=m_pluginKeyRelay->errors();
    if (m_settingsEditor) {
        auto messages=m_commandHotkeyErrors;
        if (!errors.isEmpty()) messages.insert(u"winshun.capture/capture"_s,hotkeyTakenMessage(errors.keys().first()));
        m_settingsEditor->plugins()->setCommandHotkeyErrors(messages);
    }
    if (refresh) {
        if (!errors.isEmpty()) showDesktopError(hotkeyTakenMessage(errors.keys().first()));
        m_pluginHost->notify(u"winshun.capture"_s,u"hotkeysInvalidated"_s,{},false);
    }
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

void App::setupTray()
{
    auto& d = *m_desktop;
    d.tray = std::make_unique<KStatusNotifierItem>(instanceId());
    qApp->setProperty("notifier", QVariant::fromValue(d.tray.get()));
    d.tray->setTitle(tr("LinuxShun"));
    d.tray->setStandardActionsEnabled(false);
    d.tray->setStatus(KStatusNotifierItem::Active);
    d.menu = new QMenu;
    d.tray->setContextMenu(d.menu);
    connect(d.menu, &QMenu::aboutToShow, this, [this] { showTrayMenu(); prefetchTrayMenus(); });
    const auto click = [this](const QString& action) { runTrayAction(action, steadyMs()); };
    connect(d.tray.get(), &KStatusNotifierItem::activateRequested, this, [this, click] { click(m_settings.trayLeftAction); });
    connect(d.tray.get(), &KStatusNotifierItem::secondaryActivateRequested, this, [this, click] { click(m_settings.trayMiddleAction); });
    connect(d.tray.get(), &KStatusNotifierItem::quitRequested, this, [this]{ if (prepareToQuit()) QCoreApplication::quit(); });
    refreshTrayBadge();
    d.focus = connect(qApp, &QGuiApplication::focusWindowChanged, this, [this] {
        if (m_desktop->stopping) return;
        layerfocus::activated(m_window);
        layerfocus::activated(m_clipWindow);
        const auto launcher = layerfocus::losing(m_window);
        const auto clipboard = layerfocus::losing(m_clipWindow);
        if (!launcher && !clipboard) return;
        QTimer::singleShot(90, this, [this, launcher, clipboard] {
            if (m_desktop->stopping) return;
            auto* focus = qApp->focusWindow();
            if (focus && (focus->type()==Qt::Popup || (focus->transientParent()
                && (focus->transientParent()==m_window || focus->transientParent()==m_clipWindow)))) return;
            // own：焦点给了本程序的其他窗口；other：本程序已没有焦点窗口。
            const char* to = focus ? "own window" : "another program";
            if (launcher && launcher==layerfocus::losing(m_window) && !m_launcher->pinned()
                && (!m_clipWindow || focus!=m_clipWindow)) {
                qInfo("Hiding launcher: keyboard focus moved to %s", to);
                hideLauncher();
            }
            if (clipboard && clipboard==layerfocus::losing(m_clipWindow) && !m_clipboard->pinned()
                && !m_clipboard->dragging()) {
                qInfo("Hiding clipboard: keyboard focus moved to %s", to);
                m_clipWindow->hide();
            }
        });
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
#include "Desktop.moc"
