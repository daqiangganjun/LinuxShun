#include "Adaptation.h"
#include "Host.h"
#include "access/Registry.h"
#include "access/Usage.h"
#include "desktop/ClipboardControl.h"
#include "desktop/FileManager.h"
#include "desktop/Hotkeys.h"
#include "desktop/Info.h"
#include "desktop/InputInjector.h"
#include "desktop/ModifierKeys.h"
#include "desktop/Overlays.h"
#include "desktop/Pointer.h"
#include "desktop/Report.h"
#include "desktop/ScreenCast.h"
#include "desktop/ScreenGrab.h"
#include "desktop/SecretStore.h"
#include "desktop/Select.h"
#include "desktop/Session.h"
#include "desktop/ShellControls.h"
#include "desktop/WindowList.h"
#include "plugins/DesktopFit.h"

#include <QClipboard>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QSysInfo>
#include <QTimer>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
// 各后端给出的原因原样是中文，登记在这里才能查到译文。
[[maybe_unused]] const char* const kReasons[] {
    QT_TRANSLATE_NOOP("DesktopReason", "没有会话总线。"),
    QT_TRANSLATE_NOOP("DesktopReason", "没有找到锁屏、休眠或空闲通知服务。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有提供窗口列表。请确认使用 KDE Plasma，且桌面条目声明了窗口管理接口。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不允许后台读取剪贴板。"),
    QT_TRANSLATE_NOOP("DesktopReason", "密钥环已锁定，需要先解锁。"),
    QT_TRANSLATE_NOOP("DesktopReason", "还没有默认密钥环，需要先创建一个。"),
    QT_TRANSLATE_NOOP("DesktopReason", "已取消解锁密钥环。"),
    QT_TRANSLATE_NOOP("DesktopReason", "没有可用的密钥服务，请安装并启用 GNOME Keyring、KWallet 或 KeePassXC 中的一个。"),
    QT_TRANSLATE_NOOP("DesktopReason", "密钥服务中途退出，请重试。"),
    QT_TRANSLATE_NOOP("DesktopReason", "密钥服务没有应答，请稍后重试。"),
    QT_TRANSLATE_NOOP("DesktopReason", "密钥服务拒绝了请求，请检查它的设置。"),
    QT_TRANSLATE_NOOP("DesktopReason", "需要先安装 Dolphin 文件管理器。"),
    QT_TRANSLATE_NOOP("DesktopReason", "需要先安装 Nautilus（“文件”）。"),
    QT_TRANSLATE_NOOP("DesktopReason", "这项能力已被环境变量停用。"),
    QT_TRANSLATE_NOOP("DesktopReason", "指定的桌面后端不存在。"),
    QT_TRANSLATE_NOOP("DesktopReason", "尚未接到接口上，当前仍由原有的 KDE 代码直接实现。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不向程序提供修饰键状态。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有全局快捷键门户，请在系统键盘设置里新建快捷键，命令为 linuxshun --toggle。"),
    QT_TRANSLATE_NOOP("DesktopReason", "系统没有确认快捷键。可在系统键盘设置里新建快捷键，命令为 linuxshun --toggle。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有提供屏幕投放门户。"),
    QT_TRANSLATE_NOOP("DesktopReason", "屏幕投放启动失败，请在系统对话框里允许并选中要录的屏幕。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不支持直接录制指定窗口，请改为框选区域。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有提供截图门户。"),
    QT_TRANSLATE_NOOP("DesktopReason", "系统没有给出截图。请在系统设置的应用权限里允许 LinuxShun 截屏后重试。"),
    QT_TRANSLATE_NOOP("DesktopReason", "读不到系统给出的截图。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有 layer-shell，浮动窗口按普通窗口处理。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不是 GNOME。"),
    QT_TRANSLATE_NOOP("DesktopReason", "没有找到 GNOME 的屏幕保护服务，无法熄屏。"),
    QT_TRANSLATE_NOOP("DesktopReason", "没有找到 GNOME 的会话服务，无法注销。"),
    QT_TRANSLATE_NOOP("DesktopReason", "GNOME 没有提供切换窗口和工作区的公开接口。"),
    QT_TRANSLATE_NOOP("DesktopReason", "GNOME 没有提供调节亮度的公开接口，请用系统菜单里的亮度滑块。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不向程序提供指针位置。"),
    QT_TRANSLATE_NOOP("DesktopReason", "KWin 指针跟踪脚本启动失败。请检查脚本接口与运行目录权限。"),
    QT_TRANSLATE_NOOP("DesktopReason", "KDE 全局快捷键服务没有运行。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有 KDE 全局快捷键服务。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面不是 KDE Plasma。"),
    QT_TRANSLATE_NOOP("DesktopReason", "KWin 没有提供 DPMS 接口，请检查显示器节能设置。"),
    QT_TRANSLATE_NOOP("DesktopReason", "没有找到 KDE 的会话服务，无法注销。"),
    QT_TRANSLATE_NOOP("DesktopReason", "读不到亮度，请检查 PowerDevil 和显示器 DDC/CI 设置。"),
    QT_TRANSLATE_NOOP("DesktopReason", "亮度设置失败，请检查 KDE 电源管理服务。"),
    QT_TRANSLATE_NOOP("DesktopReason", "当前桌面没有提供 KWin 截图接口。"),
};

QString reasonText(const QString& reason)
{
    return reason.isEmpty() ? reason : QCoreApplication::translate("DesktopReason", reason.toUtf8().constData());
}

template<class F> void eachBackend(F&& use)
{
    using namespace ws::desktop;
    for (Backend* backend : std::initializer_list<Backend*> {&get<Hotkeys>(), &get<ModifierKeys>(), &get<WindowList>(),
             &get<Pointer>(), &get<Overlays>(), &get<ScreenGrab>(), &get<ScreenCast>(), &get<ClipboardControl>(),
             &get<InputInjector>(), &get<desktop::Session>(), &get<SecretStore>(), &get<ShellControls>(), &get<FileManager>()})
        use(backend);
}

QString portal()
{
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) return {};
    const QStringList running = bus.interface()->registeredServiceNames();
    const QStringList installed = bus.interface()->activatableServiceNames();
    const QString name = u"org.freedesktop.portal.Desktop"_s;
    if (!running.contains(name) && !installed.contains(name)) return {};
    const QString prefix = u"org.freedesktop.impl.portal.desktop."_s;
    const auto backends = [&](const QStringList& names) {
        QStringList found;
        for (const QString& one : names)
            if (one.startsWith(prefix)) found << one.sliced(prefix.size());
        found.sort();
        return found;
    };
    auto found = backends(running);
    if (found.isEmpty()) found = backends(installed);
    return found.isEmpty() ? u"xdg-desktop-portal"_s
        : Adaptation::tr("xdg-desktop-portal（后端：%1）").arg(found.join(u", "_s));
}

[[maybe_unused]] const bool registered = [] {
    // 插件清单的适用范围用同一份数据判断。
    linuxfit::provider() = [](const QStringList& only) { return desktop::info(only); };
    return true;
}();

void registerAdaptation()
{
    qmlRegisterSingletonType<Adaptation>("LinuxShun.Desktop", 1, 0, "Adaptation",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new Adaptation; });
}
Q_COREAPP_STARTUP_FUNCTION(registerAdaptation)
QPointer<plugin::Host> pluginHost;

QVariantList runningPlugins()
{
    QVariantList rows;
    if (!pluginHost) return rows;
    const QString locale = QLocale().name();
    for (const plugin::Entry& entry : pluginHost->catalog().entries()) {
        const auto state = pluginHost->state(entry.id);
        if (!entry.manifest || !state.pid) continue;
        QVariantList asked;
        for (const access::Access& one : access::table())
            if (entry.manifest->permissions.has(one.permission)) asked << access::row(one.permission, one.hosted);
        const access::Use use = access::usage().last.value(entry.id);
        const auto used = plugin::permissionFromName(use.permission);
        rows << QVariantMap {{u"id"_s, entry.id}, {u"name"_s, entry.manifest->name.pick(locale)}, {u"official"_s, entry.trusted()},
            {u"pid"_s, qint64(state.pid)}, {u"access"_s, asked}, {u"lastUsed"_s, use.at},
            {u"lastTitle"_s, used ? access::name(*used) : QString()}};
    }
    return rows;
}
}

void Adaptation::attach(plugin::Host* host) { pluginHost = host; }

Adaptation::Source Adaptation::source {[] { return desktop::basics(); }, [] { return desktop::report(); }, runningPlugins};

Adaptation::Adaptation(QObject* parent) : QObject(parent) { refresh(); }
Adaptation::~Adaptation()
{
    if (m_watching) access::usage().changed = nullptr;
}

void Adaptation::setWatching(bool on)
{
    if (on == m_watching) return;
    m_watching = on;
    eachBackend([&](desktop::Backend* backend) {
        if (on) connect(backend, &desktop::Backend::supportChanged, this, &Adaptation::refresh);
        else disconnect(backend, &desktop::Backend::supportChanged, this, &Adaptation::refresh);
    });
    if (pluginHost) {
        if (on) connect(pluginHost, &plugin::Host::stateChanged, this, &Adaptation::refresh);
        else disconnect(pluginHost, &plugin::Host::stateChanged, this, &Adaptation::refresh);
    }
    // 用到接口时合并刷新，插件连续调用不重复算。
    access::usage().changed = !on ? std::function<void()>() : [this, pending = std::make_shared<bool>(false)] {
        if (std::exchange(*pending, true)) return;
        QTimer::singleShot(500, this, [this, pending] {
            *pending = false;
            if (m_watching) refresh();
        });
    };
    if (on) refresh();
    emit watchingChanged();
}

Adaptation::Verdict Adaptation::judge(const QJsonArray& report)
{
    QStringList missing, unavailable;
    int consent = 0;
    for (const auto& value : report) {
        const auto row = value.toObject();
        const QString state = row[u"state"_s].toString(), id = row[u"capability"_s].toString();
        if (state == u"needs-consent") ++consent;
        if (state == u"unsupported" || state == u"failed") {
            unavailable << id;
            missing << linuxfit::capabilityName(id);
        }
    }
    if (missing.isEmpty())
        return {u"full"_s, consent ? tr("全部 %1 项能力可用，其中 %2 项使用前要先授权。").arg(report.size()).arg(consent)
                                   : tr("全部 %1 项能力可用。").arg(report.size())};
    // 呼出、剪贴板、截图三样全没有时，主要功能都用不了。
    const bool none = unavailable.contains(u"hotkeys"_s) && unavailable.contains(u"clipboard"_s) && unavailable.contains(u"grab"_s);
    return {none ? u"none"_s : u"basic"_s,
        tr("%1 项能力不可用：%2。").arg(missing.size()).arg(missing.join(QCoreApplication::translate("DesktopFit", "、")))};
}

QString Adaptation::verdict() const
{
    return m_level == u"full" ? tr("完全适配") : m_level == u"basic" ? tr("基础支持") : tr("未适配");
}

void Adaptation::refresh()
{
    const QJsonObject facts = source.basics();
    const QJsonArray report = source.report();
    const auto part = [&](const char* key, const char* name) {
        return facts[QString::fromLatin1(key)].toObject()[QString::fromLatin1(name)].toString();
    };
    const auto joined = [](const QString& name, const QString& version) {
        return name.isEmpty() ? tr("读不到") : (name + u' ' + version).trimmed();
    };
    const QString desktopId = part("desktop", "id"), manager = part("fileManager", "id"),
        session = facts[u"session"_s].toString();
    QString distribution = QSysInfo::prettyProductName();
    if (distribution.isEmpty()) distribution = joined(part("os", "id"), part("os", "version"));
    const QString service = portal();
    const QList<std::pair<QString, QString>> rows {
        {tr("软件版本"), u"LinuxShun "_s + facts[u"linuxshun"_s].toString()},
        {tr("对应的上游版本"), facts[u"linuxshun"_s].toString().section(u'.', 0, 2)},
        {tr("发行版"), distribution},
        {tr("内核"), facts[u"kernel"_s].toString()},
        {tr("架构"), facts[u"arch"_s].toString()},
        {tr("显示协议"), session == u"wayland" ? u"Wayland"_s : session == u"x11" ? u"X11"_s : tr("读不到")},
        {tr("桌面"), joined(desktopId == u"kde" ? u"KDE Plasma"_s : linuxfit::desktopName(desktopId), part("desktop", "version"))},
        {tr("窗口管理器"), joined(part("windowManager", "name"), part("windowManager", "version"))},
        {tr("文件管理器"), joined(manager.isEmpty() ? manager : manager.first(1).toUpper() + manager.sliced(1), part("fileManager", "version"))},
        {tr("系统授权服务"), service.isEmpty() ? tr("没有找到 xdg-desktop-portal") : service},
    };
    QVariantList system;
    for (const auto& [label, value] : rows) system << QVariantMap {{u"label"_s, label}, {u"value"_s, value}};

    QVariantList capabilities;
    for (const auto& value : report) {
        const auto row = value.toObject();
        const QString state = row[u"state"_s].toString(), id = row[u"capability"_s].toString();
        capabilities << QVariantMap {{u"id"_s, id}, {u"name"_s, linuxfit::capabilityName(id)}, {u"state"_s, state},
            {u"stateText"_s, state == u"ready" ? tr("已连接") : state == u"needs-consent" ? tr("需要授权")
                                 : state == u"unsupported" ? tr("不支持") : tr("出错")},
            {u"reason"_s, reasonText(row[u"reason"_s].toString())},
            {u"backend"_s, row[u"backend"_s].toString() == u"none" ? QString() : row[u"backend"_s].toString()}};
    }
    const Verdict judged = judge(report);
    const QVariantList plugins = source.plugins ? source.plugins() : QVariantList();
    if (plugins == m_plugins && system == m_system && capabilities == m_capabilities && judged.level == m_level && judged.reason == m_summary) return;
    m_system = system;
    m_plugins = plugins;
    m_capabilities = capabilities;
    m_level = judged.level;
    m_summary = judged.reason;
    emit changed();
}

QString Adaptation::text() const
{
    QStringList lines {tr("是否适配：%1（%2）").arg(verdict(), m_summary)};
    const auto pair = [](const QString& label, const QString& value) { return tr("%1：%2").arg(label, value); };
    for (const auto& value : m_system) {
        const auto row = value.toMap();
        lines << pair(row[u"label"_s].toString(), row[u"value"_s].toString());
    }
    for (const auto& value : m_capabilities) {
        const auto row = value.toMap();
        const QString backend = row[u"backend"_s].toString();
        lines << pair(row[u"name"_s].toString(), row[u"stateText"_s].toString() + (backend.isEmpty() ? QString() : u" · "_s + backend));
    }
    return lines.join(u'\n');
}

void Adaptation::copy() { QGuiApplication::clipboard()->setText(text()); }
}
