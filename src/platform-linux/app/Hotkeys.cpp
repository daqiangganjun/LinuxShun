// 全局快捷键的注册、冲突提示和双击修饰键。
#include "Desktop.h"
#include "DesktopSearch.h"
#include "platform/Paster.h"
#include "clipboard/WinV.h"
#include "desktop/Select.h"
#include "desktop/kde/KGlobalAccelBus.h"
#include "desktop/ModifierKeys.h"

using namespace Qt::StringLiterals;
namespace ws {
Desktop::~Desktop()
{
    for (int id : shortcuts.keys()) unbind(id);
}

namespace {
ws::desktop::Hotkeys& shortcutService()
{
    qApp->setProperty("hotkeyComponent", instanceId()); // 各配置实例各自一个组件
    qApp->setProperty("hotkeyComponentName", u"LinuxShun"_s);
    return ws::desktop::get<ws::desktop::Hotkeys>();
}
}

bool Desktop::taken(const QString& chord)
{
    return shortcutService().probe(QKeySequence(chord)) == ws::desktop::Hotkeys::Bound::Taken;
}

ShortcutHolder shortcutHolder(const QString& keys)
{
    const auto key = QKeySequence::fromString(QString(keys).replace(u"Win+"_s, u"Meta+"_s), QKeySequence::PortableText);
    if (key.isEmpty() || qstrcmp(shortcutService().name(), "kde")) return {};
    const auto list = ws::desktop::accel::holders(key);
    if (!list || list->isEmpty()) return {};
    const auto& info = list->first();
    return {info.componentName, info.name, info.component == instanceId()};
}

void Desktop::unbind(int id)
{
    if (id==6) { winv::detach(*this); return; }
    if (auto* action = shortcuts.take(id)) {
        shortcutService().unbind(action->objectName());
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
    auto* previous = shortcuts.value(id);
    const auto name = u"open%1"_s.arg(id);
    for (const auto* action : std::as_const(shortcuts))
        if (action != previous && action->data().value<QKeySequence>() == key) return false;
    const auto title = id == 5 || id == 6 ? u"剪贴板历史"_s : id == 7 ? u"粘贴为纯文本"_s : id >= 400 ? u"插件快捷键 %1"_s.arg(id-399) : id >= 200 ? u"剪贴板条目"_s : id >= 100 ? u"收藏 %1"_s.arg(id-99) : id == 4 ? u"双击修饰键"_s
        : id == 3 ? u"设置"_s : id == 2 ? u"搜索面板"_s : u"打开 LinuxShun"_s;
    auto& service = shortcutService();
    // Pending：门户等用户在系统对话框里确认，先按已登记处理。
    const auto bound = service.bind(name, title, key);
    if (bound != ws::desktop::Hotkeys::Bound::Yes && bound != ws::desktop::Hotkeys::Bound::Pending) {
        if (isolatedTest()) qInfo("Shortcut conflict on action %d", id);
        return false;
    }
    auto* action = previous ? previous : new QAction;
    if (!previous) {
        action->setObjectName(name);
        action->setText(title);
        QObject::connect(action, &QAction::triggered, action, std::move(callback));
        QObject::connect(&service, &ws::desktop::Hotkeys::activated, action,
                         [action, name](const QString& pressed, const QString& token) {
            if (pressed != name) return;
            // 门户给的激活令牌：没有它，合成器不让新窗口拿键盘。
            if (!token.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
            action->trigger();
        });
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
            if (shortcutService().probe(QKeySequence(name)) == ws::desktop::Hotkeys::Bound::Taken) held << name;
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
    // 实际占用以 App 注册全局快捷键的结果为准。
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
    // 查询不到快捷键服务时不能说成“已被占用”。
    const auto bindProblem = [this](const QString& key) {
        const auto support = shortcutService().support();
        if (support) return hotkeyTakenMessage(key);
        if (!qstrcmp(shortcutService().name(), "portal")) return support.reason;
        return QCoreApplication::translate("ws::Launcher", "无法访问全局快捷键服务，请确认当前桌面提供全局快捷键。");
    };
    const auto bare = m_settings.doubleTapKey == u"alt" ? u"Alt"_s : m_settings.doubleTapKey == u"shift" ? u"Shift"_s : u"Control"_s;
    // 读不到修饰键状态的桌面做不了双击，设置页里灰显并写明原因，这里不再报错。
    const bool taps = bool(ws::desktop::get<ws::desktop::ModifierKeys>().support());
    auto key = m_settings.doubleCtrl && taps ? bare : QString();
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
        const auto message = bindProblem(bare);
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
    const auto pieError=desktop.bind(10,pieKey,[this]{showDropPie();}) ? QString() : bindProblem(pieKey);
    if (m_settingsEditor) m_settingsEditor->setDropPieHotkeyError(pieError);
    if (!pieError.isEmpty() && desktop.errors.value(10)!=pieError) showDesktopError(pieError);
    desktop.errors[10]=pieError;
    const auto clipTap=m_settings.clipboardTapKey();
    const auto family=tapkey::family(clipTap);
    const auto clipKey=!taps ? QString() : family==u"ctrl" ? u"Control"_s : family==u"alt" ? u"Alt"_s : family==u"shift" ? u"Shift"_s : QString();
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
        const auto problem=bindProblem(clipKey);
        if (desktop.errors.value(8)!=problem) showDesktopError(problem);
        desktop.errors[8]=problem;
    }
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

void App::syncCaptureKeys(bool refresh)
{
    updateScreenshotPlugin();
    if (!m_pluginKeyRelay || !m_pluginHost) return;
    if (refresh) {
        for (const auto& entry : m_pluginHost->catalog().entries())
            if (entry.id!=u"linuxshun.capture" && entry.manifest && entry.manifest->resident()
                    && m_pluginHost->catalog().enabled(entry.id))
                m_pluginHost->notify(entry.id,u"hotkeysInvalidated"_s,{},false);
    }
    if (!screenshotPluginOn()) return;
    const auto errors=m_pluginKeyRelay->errors();
    if (m_settingsEditor) {
        auto messages=m_commandHotkeyErrors;
        if (!errors.isEmpty()) messages.insert(u"linuxshun.capture/capture"_s,hotkeyTakenMessage(errors.keys().first()));
        m_settingsEditor->plugins()->setCommandHotkeyErrors(messages);
    }
    if (refresh) {
        if (!errors.isEmpty()) showDesktopError(hotkeyTakenMessage(errors.keys().first()));
        m_pluginHost->notify(u"linuxshun.capture"_s,u"hotkeysInvalidated"_s,{},false);
    }
}
}
