// --preview-adaptation：运行状况 › 软件适配状况。数据和键鼠代理都是替身，顺带检查开关、实时更新和搜索。
// PREVIEW_STYLE=fluent|brand|tactile|liquid PREVIEW_DARK=0|1 PREVIEW_BROKER=none|empty PREVIEW_LANG=zh|en|ru
#include "PreviewAdaptation.h"
#include "app/Adaptation.h"
#include "decor/WindowDecor.h"
#include "access/Registry.h"
#include "i18n/LinuxTexts.h"
#include "Backup.h"
#include "PluginSettings.h"
#include "FileIconProvider.h"
#include "Settings.h"
#include "SettingsEditor.h"
#include "SystemTheme.h"
#include "Updater.h"
#include "WindowFrame.h"

#include <QDeadlineTimer>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>

using namespace Qt::StringLiterals;
using namespace ws;
using ws::plugin::Permission;

namespace {
// linuxInput 的测试替身，接口照 InputBroker。
class FakeInput : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state MEMBER state NOTIFY changed)
    Q_PROPERTY(QString reason MEMBER reason NOTIFY changed)
    Q_PROPERTY(QVariantList clients MEMBER clients NOTIFY changed)
public:
    QString state = u"connected"_s, reason = u"键盘和鼠标已授权，重新登录后自动恢复。"_s;
    QVariantList clients;
    int connects = 0, disconnects = 0;
    Q_INVOKABLE void connectInput() { ++connects; state = u"connected"_s; emit changed(); }
    Q_INVOKABLE void disconnectInput() { ++disconnects; state = u"off"_s; emit changed(); }
    Q_INVOKABLE void setAllowed(const QString& id, bool on)
    {
        for (auto& value : clients) {
            auto client = value.toMap();
            if (client[u"id"_s] == id) {
                client[u"allowed"_s] = on;
                value = client;
            }
        }
        emit changed();
    }
signals:
    void changed();
};

QJsonObject basics()
{
    const auto named = [](const char* key, const QString& value, const QString& version) {
        return QJsonObject {{QString::fromLatin1(key), value}, {u"version"_s, version}};
    };
    return {{u"os"_s, named("id", u"ubuntu"_s, u"26.04"_s)}, {u"kernel"_s, u"7.0.0-56-generic"_s}, {u"arch"_s, u"x86_64"_s},
        {u"session"_s, u"wayland"_s}, {u"desktop"_s, named("id", u"kde"_s, u"6.6.7"_s)},
        {u"windowManager"_s, named("name", u"KWin"_s, u"6.6.7"_s)}, {u"fileManager"_s, named("id", u"dolphin"_s, u"25.12.3"_s)},
        {u"linuxshun"_s, u"0.99.16.2"_s}};
}
QString grabState = u"ready"_s;
QJsonArray report()
{
    const auto row = [](const char* id, const QString& state, const char* backend, const QString& reason = {}) {
        return QJsonObject {{u"capability"_s, QString::fromLatin1(id)}, {u"state"_s, state},
            {u"backend"_s, QString::fromLatin1(backend)}, {u"reason"_s, reason}};
    };
    return {row("hotkeys", u"ready"_s, "kde"), row("modifiers", u"ready"_s, "kde"), row("windows", u"ready"_s, "kde"),
        row("pointer", u"failed"_s, "kde", u"KWin 指针跟踪脚本启动失败。请检查脚本接口与运行目录权限。"_s),
        row("overlays", u"ready"_s, "layer"), row("grab", grabState, "kde"), row("cast", u"ready"_s, "kde"),
        row("clipboard", u"ready"_s, "data-control"), row("input", u"needs-consent"_s, "portal"),
        row("session", u"ready"_s, "freedesktop"),
        row("secrets", u"needs-consent"_s, "secret-service", u"密钥环已锁定，需要先解锁。"_s),
        row("shell", u"ready"_s, "kde"),
        row("files", u"unsupported"_s, "none", u"需要先安装 Dolphin 文件管理器。"_s)};
}

QVariantList plugins()
{
    const auto row = [](Permission permission) { return access::row(permission, access::find(permission)->hosted); };
    return {QVariantMap {{u"id"_s, u"linuxshun.gestures"_s}, {u"name"_s, u"鼠标手势"_s}, {u"official"_s, true}, {u"pid"_s, 4388},
                {u"access"_s, QVariantList {row(Permission::InputKeyboard), row(Permission::InputPointer), row(Permission::Ui),
                    row(Permission::SelectionRead)}}, {u"lastUsed"_s, QDateTime::currentDateTime()}, {u"lastTitle"_s, access::name(Permission::SelectionRead)}},
        QVariantMap {{u"id"_s, u"me.clicker"_s}, {u"name"_s, u"连点器"_s}, {u"official"_s, false}, {u"pid"_s, 5120},
            {u"access"_s, QVariantList {row(Permission::InputPointer), row(Permission::Network)}}, {u"lastUsed"_s, QDateTime()}, {u"lastTitle"_s, QString()}}};
}

// 打开插件时的确认框。official unofficial dangerous none update
QVariantMap question(const QString& which)
{
    const auto row = [](Permission permission, bool enforced, const QString& note = {}) { return access::row(permission, enforced, note); };
    const auto first = [](const QString& text) {
        return QVariantMap {{u"name"_s, QString()}, {u"text"_s, text}, {u"enforced"_s, true}, {u"note"_s, QString()}};
    };
    const bool third = which == u"unofficial" || which == u"dangerous";
    QVariantList rows {first(third ? u"在沙箱里运行：看不到你的主目录、其他程序和桌面会话，只能写自己的数据文件夹。下面没列出的都不允许。"_s
                                   : u"以当前用户身份运行，不提升权限。"_s)};
    if (which == u"official") rows << row(Permission::Ui, false) << row(Permission::WinshunOpen, true);
    if (which == u"unofficial") rows << row(Permission::Network, false, u"也能访问本机和局域网里的服务。"_s) << row(Permission::Notifications, true);
    if (which == u"dangerous")
        rows << row(Permission::InputKeyboard, true) << row(Permission::InputPointer, true) << row(Permission::Processes, true)
             << row(Permission::ClipboardRead, true) << row(Permission::SystemInfo, true);
    if (which == u"update") rows << row(Permission::InputKeyboard, true) << row(Permission::SelectionRead, true) << row(Permission::Ui, false);
    return {{u"id"_s, u"demo"_s}, {u"name"_s, third ? u"连点器"_s : u"鼠标手势"_s}, {u"version"_s, u"1.2.0"_s},
        {u"author"_s, third ? u"someone"_s : u"daqiangganjun"_s}, {u"source"_s, third ? u"你的插件文件夹"_s : u"随 LinuxShun 安装"_s},
        {u"permissions"_s, rows}, {u"unofficial"_s, third}, {u"more"_s, which == u"update"},
        {u"newNames"_s, which == u"update" ? QStringList {u"input:keyboard"_s} : QStringList()}, {u"folders"_s, QVariantList()}};
}

QList<QQuickItem*> items(QQuickItem* root, const QString& name)
{
    QList<QQuickItem*> found;
    if (root->objectName() == name) found << root;
    for (auto* child : root->childItems()) found << items(child, name);
    return found;
}
void settle(int ms)
{
    QDeadlineTimer limit(ms);
    while (!limit.hasExpired()) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}
}

int previewAdaptation(const QString& file)
{
    const auto fail = [](const char* why) {
        qCritical("Adaptation preview failed: %s", why);
        return 1;
    };
    Settings prefs;
    prefs.explorerMenu = false;
    prefs.uriProtocol = false;
    SettingsEditor editor(prefs, u"software"_s);
    WindowFrame frame(true);
    Updater updater;
    Backup backup;
    Adaptation::source = {basics, report, plugins};
    const auto broker = qEnvironmentVariable("PREVIEW_BROKER");
    FakeInput input;
    const auto now = QDateTime::currentDateTime();
    const auto client = [&](const char* id, const QString& name, int pid, bool keyboard, bool pointer, bool allowed, bool active,
                            const QDateTime& used) {
        return QVariantMap {{u"id"_s, QString::fromLatin1(id)}, {u"name"_s, name}, {u"pid"_s, pid}, {u"keyboard"_s, keyboard},
            {u"pointer"_s, pointer}, {u"allowed"_s, allowed}, {u"active"_s, active}, {u"lastUsed"_s, used}, {u"official"_s, !QString::fromLatin1(id).startsWith(u"me.")}};
    };
    if (broker == u"empty") Adaptation::source.plugins = [] { return QVariantList(); };
    if (broker != u"empty")
        input.clients = {client("app", u"自动粘贴"_s, 4120, true, false, true, false, now.addSecs(-600)),
            client("linuxshun.gestures", u"鼠标手势"_s, 4388, true, true, true, true, now),
            client("me.clicker", u"连点器"_s, 5120, false, true, false, false, {})};
    else {
        input.state = u"lost"_s;
        input.reason = u"系统授权已结束，自动粘贴和手势按键暂停。"_s;
    }

    static QTranslator catalog;
    linuxtexts::use(catalog, u"linuxshun"_s, qEnvironmentVariable("PREVIEW_LANG", u"zh"_s));
    SystemTheme::setUiStyle(qEnvironmentVariable("PREVIEW_STYLE", u"fluent"_s));
    decor::setColorScheme(qEnvironmentVariable("PREVIEW_DARK") == u"1"_s
        ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    bool warnings = false;
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const auto&) { warnings = true; });
    engine.addImageProvider(u"fileicon"_s, new FileIconProvider);
    if (broker != u"none") engine.rootContext()->setContextProperty(u"linuxInput"_s, &input);
    engine.setInitialProperties({{u"editor"_s, QVariant::fromValue(&editor)}, {u"frame"_s, QVariant::fromValue(&frame)},
        {u"updater"_s, QVariant::fromValue(&updater)}, {u"backup"_s, QVariant::fromValue(&backup)}});
    engine.loadFromModule(u"LinuxShun"_s, u"SettingsWindow"_s);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    if (!window) return fail("no window");
    const auto dialog = qEnvironmentVariable("PREVIEW_DIALOG");
    window->resize(920, dialog.isEmpty() ? qEnvironmentVariable("PREVIEW_HEIGHT", u"1900"_s).toInt() : 720);
    window->show();
    settle(300);
    if (!dialog.isEmpty()) {
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"plugins"_s), Q_ARG(QVariant, 0));
        settle(600);
        emit editor.plugins()->confirmationNeeded(question(dialog));
        settle(900);
        const auto shot = window->grabWindow();
        if (!shot.save(file)) return fail("cannot save");
        if (warnings) return fail("QML warnings");
        qInfo().noquote() << "Captured" << file << shot.size();
        return 0;
    }
    QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"health"_s), Q_ARG(QVariant, 1));
    settle(900);
    if (window->property("currentTab").toInt() != 1) return fail("tab not shown");
    auto* root = window->contentItem();
    const auto one = [&](const QString& name) { return items(root, name).value(0); };
    auto* adaptation = engine.singletonInstance<Adaptation*>("LinuxShun.Desktop", "Adaptation");
    if (!adaptation || !adaptation->watching()) return fail("not watching while the page is up");
    if (!one(u"adaptCapability-hotkeys"_s) || !one(u"adaptSystem"_s)) return fail("rows missing");
    if (adaptation->level() != u"basic") return fail("unexpected verdict");
    const auto image = window->grabWindow();
    if (!image.save(file)) return fail("cannot save");

    if (broker == u"none") {
        if (!one(u"adaptGrantState"_s) || one(u"adaptGrantState"_s)->property("text").toString().isEmpty()
            || !one(u"adaptClient-me.clicker"_s) || one(u"adaptAllow-me.clicker"_s)->isVisible())
            return fail("missing broker not shown as disconnected");
    } else if (broker == u"empty") {
        if (!one(u"adaptNoClients"_s) || !one(u"adaptNoClients"_s)->isVisible()) return fail("empty list not explained");
        QMetaObject::invokeMethod(one(u"adaptGrantButton"_s), "clicked");
        if (input.connects != 1) return fail("grant button");
    } else {
        auto* toggle = one(u"adaptAllow-linuxshun.gestures"_s);
        if (!toggle) return fail("no client switch");
        QMetaObject::invokeMethod(toggle, "toggled", Q_ARG(bool, false));
        settle(100);
        toggle = one(u"adaptAllow-linuxshun.gestures"_s);
        if (!toggle || toggle->property("checked").toBool()) return fail("switch does not follow the broker");
        QMetaObject::invokeMethod(one(u"adaptGrantButton"_s), "clicked");
        settle(100);
        if (input.disconnects != 1 || one(u"adaptState-input"_s)->property("text") != one(u"adaptState-secrets"_s)->property("text"))
            return fail("input row does not follow the broker");
        // 状态变化实时反映。
        const auto before = one(u"adaptState-grab"_s)->property("text").toString();
        grabState = u"failed"_s;
        adaptation->refresh();
        settle(100);
        if (one(u"adaptState-grab"_s)->property("text").toString() == before) return fail("no live update");
        if (const auto text = adaptation->text(); !text.contains(u"6.6.7") || text.contains(qEnvironmentVariable("HOME"))
                || text.contains(QSysInfo::machineHostName()))
            return fail("copied text");
        // 设置搜索能找到这些行。
        auto* search = window->findChild<QObject*>(u"settingsSearchBox"_s);
        if (!search) return fail("no search box");
        for (const QString& word : {u"窗口列表"_s, u"内核"_s, u"鼠标手势"_s}) {
            if (qEnvironmentVariable("PREVIEW_LANG", u"zh"_s) != u"zh"_s) break;
            QMetaObject::invokeMethod(search, "setText", Q_ARG(QVariant, word));
            const QString expected = word == u"内核" ? u"adaptSystem"_s
                : word == u"鼠标手势" ? u"adaptClient-linuxshun.gestures"_s : u"adaptCapability-windows"_s;
            QDeadlineTimer limit(8000);
            while (!limit.hasExpired() && !(one(expected) && one(expected)->isVisible())) settle(100);
            if (!one(expected) || !one(expected)->isVisible()) return fail("search does not find a row");
        }
        QMetaObject::invokeMethod(search, "clear");
    }
    QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"health"_s), Q_ARG(QVariant, 0));
    settle(300);
    if (adaptation->watching()) return fail("still watching on the other tab");
    if (warnings) return fail("QML warnings");
    qInfo().noquote() << "Captured" << file << image.size();
    return 0;
}

#include "PreviewAdaptation.moc"
