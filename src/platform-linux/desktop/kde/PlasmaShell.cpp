#include "desktop/ShellControls.h"
#include "core/SystemCatalog.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QFileSystemWatcher>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <glib.h>
#include <wayland-client.h>

#include "kde-dpms.h"

#include <cstring>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto kwin = u"org.kde.KWin"_s;
const auto shutdown = u"org.kde.Shutdown"_s;
const auto accel = u"org.kde.kglobalaccel"_s;
const auto colors = u"plasma-apply-colorscheme"_s;

QString kdeglobals() { return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + u"/kdeglobals"_s; }
QString takeString(char* p)
{
    auto string = QString::fromUtf8(p);
    g_free(p);
    return string;
}
bool offered(const QString& service)
{
    auto* bus = QDBusConnection::sessionBus().interface();
    if (!bus) return false;
    if (bus->isServiceRegistered(service)) return true;
    const QDBusReply<QStringList> startable = bus->call(u"ListActivatableNames"_s);
    return startable.isValid() && startable.value().contains(service);
}

// 熄屏用自己的 Wayland 连接，调用方在哪个线程、有没有 Wayland 界面都可以。
class Dpms {
public:
    Dpms()
    {
        display = wl_display_connect(nullptr);
        if (!display) return;
        registry = wl_display_get_registry(display);
        static const wl_registry_listener globals{
            [](void* data, wl_registry* registry, uint32_t id, const char* interface, uint32_t) {
                auto* self = static_cast<Dpms*>(data);
                if (!strcmp(interface, "wl_output"))
                    self->outputs.append(static_cast<wl_output*>(wl_registry_bind(registry, id, &wl_output_interface, 1)));
                if (!strcmp(interface, "org_kde_kwin_dpms_manager"))
                    self->manager = static_cast<org_kde_kwin_dpms_manager*>(
                        wl_registry_bind(registry, id, &org_kde_kwin_dpms_manager_interface, 1));
            }, [](void*, wl_registry*, uint32_t) {}};
        wl_registry_add_listener(registry, &globals, this);
        wl_display_roundtrip(display);
    }
    ~Dpms()
    {
        for (auto* output : outputs) wl_output_destroy(output);
        if (manager) org_kde_kwin_dpms_manager_destroy(manager);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
    bool ready() const { return manager && !outputs.isEmpty(); }
    // 有一块显示器支持就算成功。
    bool off()
    {
        if (!ready()) return false;
        struct Device { bool supported = false; org_kde_kwin_dpms* dpms = nullptr; };
        static const org_kde_kwin_dpms_listener listener{
            [](void* data, auto*, uint32_t on) { static_cast<Device*>(data)->supported = on; },
            [](void*, auto*, uint32_t) {},
            [](void*, auto*) {}};
        QList<Device*> devices;
        for (auto* output : outputs) {
            auto* device = new Device;
            device->dpms = org_kde_kwin_dpms_manager_get(manager, output);
            org_kde_kwin_dpms_add_listener(device->dpms, &listener, device);
            devices.append(device);
        }
        wl_display_roundtrip(display);
        bool any = false;
        for (auto* device : devices) {
            if (device->supported) {
                org_kde_kwin_dpms_set(device->dpms, ORG_KDE_KWIN_DPMS_MODE_OFF);
                any = true;
            }
            org_kde_kwin_dpms_release(device->dpms);
        }
        wl_display_roundtrip(display);
        qDeleteAll(devices);
        return any;
    }
private:
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    org_kde_kwin_dpms_manager* manager = nullptr;
    QList<wl_output*> outputs;
};

class PlasmaShell final : public ShellControls {
    Q_OBJECT
    Support m_support{State::Unsupported, "no-plasma", u"当前桌面不是 KDE Plasma。"_s};
    QFileSystemWatcher m_watcher;
public:
    PlasmaShell()
    {
        auto* bus = QDBusConnection::sessionBus().interface();
        // 只装了系统设置模块时也要能列出和打开它们。
        if (qgetenv("XDG_CURRENT_DESKTOP").split(':').contains("KDE")
            || !QStandardPaths::findExecutable(u"systemsettings"_s).isEmpty()
            || (bus && (bus->isServiceRegistered(kwin) || bus->isServiceRegistered(u"org.kde.plasmashell"_s))))
            m_support = {State::Ready, "ok", {}};
        m_watcher.setParent(this);
        if (QFile::exists(kdeglobals())) m_watcher.addPath(kdeglobals());
        connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] {
            if (!m_watcher.files().contains(kdeglobals())) m_watcher.addPath(kdeglobals());
            emit darkChanged();
        });
    }
    const char* name() const override { return "kde"; }
    Support support() const override { return m_support; }

    Support can(Action action) const override
    {
        if (!m_support) return m_support;
        const Support ready{State::Ready, "ok", {}};
        switch (action) {
        case Action::ScreenOff:
            if (Dpms().ready()) return ready;
            return {State::Unsupported, "no-dpms", u"KWin 没有提供 DPMS 接口，请检查显示器节能设置。"_s};
        case Action::LogOut:
            if (offered(shutdown)) return ready;
            return {State::Unsupported, "no-ksmserver", u"没有找到 KDE 的会话服务，无法注销。"_s};
        default:
            if (offered(accel)) return ready;
            return {State::Unsupported, "no-kglobalaccel", u"当前桌面没有 KDE 全局快捷键服务。"_s};
        }
    }
    bool run(Action action) override
    {
        if (!m_support) return false;
        if (action == Action::ScreenOff) return Dpms().off();
        QDBusMessage request;
        if (action == Action::LogOut)
            request = QDBusMessage::createMethodCall(shutdown, u"/Shutdown"_s, shutdown, u"logout"_s);
        else {
            request = QDBusMessage::createMethodCall(accel, u"/component/kwin"_s, u"org.kde.kglobalaccel.Component"_s,
                                                     u"invokeShortcut"_s);
            request << (action == Action::Overview ? u"Overview"_s : action == Action::NextWindow ? u"Walk Through Windows"_s
                        : action == Action::PreviousDesktop ? u"Switch to Previous Desktop"_s : u"Switch to Next Desktop"_s);
        }
        const auto reply = QDBusConnection::sessionBus().call(request, QDBus::Block, action == Action::LogOut ? 1500 : 400);
        if (reply.type() == QDBusMessage::ErrorMessage) qWarning() << "Shell action failed:" << reply.errorName();
        return reply.type() == QDBusMessage::ReplyMessage;
    }

    std::optional<bool> dark() const override
    {
        if (!m_support || QStandardPaths::findExecutable(colors).isEmpty()) return {};
        QSettings config(kdeglobals(), QSettings::IniFormat);
        const auto rgb = config.value(u"Colors:Window/BackgroundNormal"_s).toStringList();
        return rgb.size() >= 3 ? (rgb[0].toInt() * 3 + rgb[1].toInt() * 6 + rgb[2].toInt() < 1280)
                               : config.value(u"ColorScheme"_s).toString().contains(u"dark", Qt::CaseInsensitive);
    }
    bool setDark(bool on) override
    {
        if (!m_support) return false;
        QProcess process;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"LC_ALL"_s, u"C"_s);
        process.setProcessEnvironment(env);
        process.start(colors, {on ? u"BreezeDark"_s : u"BreezeLight"_s});
        if (process.waitForFinished(2200) && process.exitStatus() == QProcess::NormalExit && !process.exitCode()) return true;
        qWarning() << "Cannot apply color scheme:" << process.errorString() << process.exitCode();
        return false;
    }

    Support changeBrightness(int percent) override
    {
        if (!m_support) return m_support;
        const auto service = u"org.kde.Solid.PowerManagement"_s;
        const auto call = [&](const QString& method, const QVariantList& arguments = {}) {
            auto request = QDBusMessage::createMethodCall(service, u"/org/kde/Solid/PowerManagement/Actions/BrightnessControl"_s,
                service + u".Actions.BrightnessControl"_s, method);
            request.setArguments(arguments);
            return QDBusConnection::sessionBus().call(request, QDBus::Block, 300);
        };
        const QDBusReply<int> level = call(u"brightness"_s), max = call(u"brightnessMax"_s);
        if (!level.isValid() || !max.isValid() || max.value() <= 0)
            return {State::Failed, "brightness-read", u"读不到亮度，请检查 PowerDevil 和显示器 DDC/CI 设置。"_s};
        const int next = std::clamp(level.value() + qRound(max.value() * percent / 100.), 0, max.value());
        if (call(u"setBrightness"_s, {next}).type() == QDBusMessage::ErrorMessage)
            return {State::Failed, "brightness-write", u"亮度设置失败，请检查 KDE 电源管理服务。"_s};
        return {State::Ready, "ok", {}};
    }

    void settings(std::vector<PlaceInfo>& places, const std::stop_token& stop) override
    {
        if (!m_support) return;
        QSet<QString> known;
        const auto locale = QLocale().name().toUtf8();
        static const QRegularExpression module(u"^kcm_[a-zA-Z0-9_-]+$"_s);
        for (const auto& dir : QStandardPaths::locateAll(QStandardPaths::ApplicationsLocation, QString(),
                                                         QStandardPaths::LocateDirectory)) {
            for (const auto& file : QDir(dir).entryInfoList({u"kcm_*.desktop"_s}, QDir::Files)) {
                if (stop.stop_requested()) return;
                const auto id = file.completeBaseName();
                if (!module.match(id).hasMatch() || known.contains(id)) continue;
                std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)> config(g_key_file_new(), g_key_file_unref);
                if (!g_key_file_load_from_file(config.get(), QFile::encodeName(file.absoluteFilePath()),
                        G_KEY_FILE_KEEP_TRANSLATIONS, nullptr)) continue;
                const auto value = [&](const char* key) {
                    return takeString(g_key_file_get_string(config.get(), "Desktop Entry", key, nullptr));
                };
                const auto cmd = value("Exec").section(u' ', 0, 1);
                if (value("Hidden") == u"true" || (cmd != u"systemsettings "_s + id && cmd != u"kcmshell6 "_s + id)) continue;
                PlaceInfo p;
                p.key = u"kde/"_s + id;
                p.name = takeString(g_key_file_get_locale_string(config.get(), "Desktop Entry", "Name", locale.constData(), nullptr));
                if (p.name.isEmpty()) continue;
                p.command = cmd;
                p.kind = AppKind::Setting;
                p.page = true;
                p.icon = value("Icon");
                p.keywords = {id.mid(4), value("Name"), value("Name[zh_CN]"), value("Name[ru]")};
                p.keywords.removeAll(QString());
                places.push_back(std::move(p));
                known.insert(id);
            }
        }
    }
    QStringList settingsCommand(const QString& id) const override
    {
        static const QRegularExpression command(u"^(systemsettings|kcmshell6) (kcm_[a-zA-Z0-9_-]+)$"_s);
        const auto match = command.match(id);
        if (!m_support || !match.hasMatch()) return {};
        return {match.captured(1), match.captured(2)};
    }
};
}
std::unique_ptr<ShellControls> makePlasmaShell() { return std::make_unique<PlasmaShell>(); }
}
#include "PlasmaShell.moc"
