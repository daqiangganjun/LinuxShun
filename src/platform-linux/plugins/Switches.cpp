#include "Power.h"
#include "Dolphin.h"
#include "Unsupported.h"
#include "platform/SystemSwitches.h"
#include "platform/SwitchAudio.h"
#include "platform/SwitchKeepAwake.h"
#include "platform/SwitchRadios.h"
#include "platform/SwitchTheme.h"
#include <QDBusConnection>
#include <QDBusReply>
#include <QDBusMetaType>
#include <QDir>
#include <QFileSystemWatcher>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
using Bus = QDBusConnection;
using Kind = SwitchIntent::Kind;
using Value = SwitchState::Value;
using Availability = SwitchState::Availability;
using Interfaces = QMap<QString,QVariantMap>;
using Objects = QMap<QDBusObjectPath,Interfaces>;
const auto login = u"org.freedesktop.login1"_s;
const auto loginPath = u"/org/freedesktop/login1"_s;
const auto manager = login + u".Manager";
const auto saver = u"org.freedesktop.ScreenSaver"_s;
const auto nm = u"org.freedesktop.NetworkManager"_s;
const auto nmPath = u"/org/freedesktop/NetworkManager"_s;
const auto props = u"org.freedesktop.DBus.Properties"_s;
const auto blue = u"org.bluez"_s;
const auto adapter = u"org.bluez.Adapter1"_s;
QDBusMessage call(Bus bus, QString name, QString path, QString iface, QString member, QVariantList args = {}, int timeout = 1500)
{
    auto request = QDBusMessage::createMethodCall(name,path,iface,member);
    request.setArguments(args);
    request.setInteractiveAuthorizationAllowed(member == u"Set" || member == u"Inhibit" || iface == manager);
    auto reply = bus.call(request,QDBus::Block,timeout);
    if (reply.type() == QDBusMessage::ErrorMessage) qWarning() << name << member << reply.errorName();
    return reply;
}
bool ok(const QDBusMessage& reply) { return reply.type() == QDBusMessage::ReplyMessage; }
QVariant nmProperty(const QString& key, const QString& device = {})
{
    QDBusReply<QDBusVariant> reply = call(Bus::systemBus(), nm, device.isEmpty() ? nmPath : device, props, u"Get"_s,
        {device.isEmpty() ? nm : nm + u".Device", key});
    return reply.isValid() ? reply.value().variant() : QVariant();
}
QByteArray run(QString program, QStringList args)
{
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"LC_ALL"_s,u"C"_s);
    process.setProcessEnvironment(env);
    process.start(program,args);
    if (process.waitForFinished(2200) && process.exitStatus() == QProcess::NormalExit && !process.exitCode()) {
        const auto output = process.readAllStandardOutput();
        return output.isNull() ? QByteArray("") : output;
    }
    qWarning() << "Switch command failed:" << program << process.errorString() << process.exitCode();
    return {};
}
QString local(QString zh, QString en) { return QLocale().language() == QLocale::Chinese ? zh : en; }
SwitchState unavailable(QString zh, QString en)
{
    SwitchState s;
    s.availability = Availability::Unsupported;
    s.note = local(zh,en);
    return s;
}

class Lid final : public PowerPlans {
    QUuid plan = QUuid::createUuid();
    std::unique_ptr<Inhibitor> lock;
public:
    bool lidPresent() override
    {
        QDBusReply<QDBusVariant> r = call(Bus::systemBus(), u"org.freedesktop.UPower"_s,
            u"/org/freedesktop/UPower"_s,props,u"Get"_s,{u"org.freedesktop.UPower"_s,u"LidIsPresent"_s});
        return r.isValid() ? r.value().variant().toBool() : QDir(u"/proc/acpi/button/lid"_s).exists();
    }
    bool lidByPolicy() override { return false; }
    QUuid active() override { return plan; }
    std::optional<LidActions> lid(const QUuid&) override { return lock ? LidActions{} : LidActions{1,1}; }
    bool setLid(const QUuid&, const LidActions& actions) override
    {
        lock.reset();
        if (actions.ac || actions.dc) return true;
        auto request = std::make_unique<Inhibitor>();
        if (!request->hold(u"handle-lid-switch"_s)) return false;
        lock = std::move(request);
        return true;
    }
};
QString kdeglobals() { return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + u"/kdeglobals"; }

class Controls : public QObject, public SwitchBackend {
    Q_OBJECT
    Notify notify;
    QProcess pulse;
    QFileSystemWatcher watcher;
    QStringList adapters;
    const QString sink = u"@DEFAULT_SINK@"_s;
public:
    QStringList ids() const override
    {
        return {u"theme"_s,u"bluetooth"_s,u"wlan"_s,u"volume"_s,u"hidden-files"_s,u"file-extensions"_s};
    }
    void watch(Notify changed) override
    {
        notify = std::move(changed);
        for (const auto& service : {nm,blue})
            Bus::systemBus().connect(service,{},props,u"PropertiesChanged"_s,this,SLOT(radioChanged()));
        if (QFile::exists(kdeglobals())) watcher.addPath(kdeglobals());
        connect(&watcher,&QFileSystemWatcher::fileChanged,this,[this] {
            if (!watcher.files().contains(kdeglobals())) watcher.addPath(kdeglobals());
            notify(u"theme"_s);
        });
        connect(&pulse,&QProcess::readyReadStandardOutput,this,[this] {
            auto changes = pulse.readAllStandardOutput();
            if (changes.contains("sink") || changes.contains("server")) notify(u"volume"_s);
        });
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"LC_ALL"_s,u"C"_s);
        pulse.setProcessEnvironment(environment);
        if (!QStandardPaths::findExecutable(u"pactl"_s).isEmpty()) pulse.start(u"pactl"_s,{u"subscribe"_s});
    }
    ~Controls() override
    {
        if (pulse.state() != QProcess::NotRunning) {
            pulse.terminate();
            if (!pulse.waitForFinished(250)) { pulse.kill(); pulse.waitForFinished(250); }
        }
    }
    SwitchState read(const QString& id) override
    {
        if (id == u"theme") {
            QSettings config(kdeglobals(), QSettings::IniFormat);
            const auto rgb = config.value(u"Colors:Window/BackgroundNormal"_s).toStringList();
            const bool dark = rgb.size() >= 3 ? (rgb[0].toInt()*3 + rgb[1].toInt()*6 + rgb[2].toInt() < 1280)
                : config.value(u"ColorScheme"_s).toString().contains(u"dark",Qt::CaseInsensitive);
            if (QStandardPaths::findExecutable(u"plasma-apply-colorscheme"_s).isEmpty())
                return unavailable(u"需要 Plasma 的配色工具，请安装 plasma-workspace"_s,u"Needs the Plasma color scheme tool. Install plasma-workspace"_s);
            return SwitchTheme::stateOf(dark,dark,false);
        }
        if (id == u"volume") {
            if (QStandardPaths::findExecutable(u"pactl"_s).isEmpty())
                return unavailable(u"需要 pactl，请安装 pulseaudio-utils"_s,u"Needs pactl. Install pulseaudio-utils"_s);
            auto level = QString::fromLatin1(run(u"pactl"_s, {u"get-sink-volume"_s,sink}));
            auto mute = run(u"pactl"_s, {u"get-sink-mute"_s,sink});
            auto match = QRegularExpression(u"(\\d+)%"_s).match(level);
            if (!match.hasMatch() || !mute.contains("Mute:"))
                return unavailable(u"请检查 PipeWire 音频服务和默认输出设备"_s,u"Check PipeWire and the default output device"_s);
            return SwitchAudio::stateOf(match.captured(1).toInt(),mute.contains("yes"),{});
        }
        using Power = SwitchRadios::Power;
        std::vector<Power> radios;
        if (id == u"wlan") {
            const auto enabled = nmProperty(u"WirelessEnabled"_s);
            if (!enabled.isValid()) return unavailable(u"请启动 NetworkManager 服务"_s,u"Start NetworkManager"_s);
            QDBusReply<QList<QDBusObjectPath>> devices = call(Bus::systemBus(), nm, nmPath, nm, u"GetDevices"_s);
            if (!devices.isValid()) return unavailable(u"无法枚举 WLAN 设备，请检查 NetworkManager 权限"_s,
                                                        u"Check NetworkManager permissions to list Wi-Fi devices"_s);
            const auto hardware = nmProperty(u"WirelessHardwareEnabled"_s);
            bool connected = false;
            for (const auto& path : devices.value()) {
                if (nmProperty(u"DeviceType"_s,path.path()).toUInt() != 2) continue;
                radios.push_back(!hardware.toBool() ? Power::Disabled : enabled.toBool() ? Power::On : Power::Off);
                connected |= nmProperty(u"State"_s,path.path()).toUInt() == 100;
            }
            const bool primary = connected && nmProperty(u"PrimaryConnectionType"_s).toString() == u"802-11-wireless";
            return SwitchRadios::stateOf(id,SwitchRadios::Access::Allowed,radios,connected,
                                         primary && nmProperty(u"Connectivity"_s).toUInt() == 4);
        }
        if (id == u"bluetooth") {
            adapters.clear();
            QDBusReply<Objects> list = call(Bus::systemBus(),blue,u"/"_s,u"org.freedesktop.DBus.ObjectManager"_s,u"GetManagedObjects"_s);
            if (!list.isValid()) return unavailable(u"请启动 BlueZ 蓝牙服务"_s,u"Start the BlueZ service"_s);
            for (auto [path, interfaces] : list.value().asKeyValueRange()) {
                if (!interfaces.contains(adapter)) continue;
                adapters.append(path.path());
                radios.push_back(interfaces[adapter][u"Powered"_s].toBool() ? Power::On : Power::Off);
            }
            return SwitchRadios::stateOf(id,SwitchRadios::Access::Allowed,radios);
        }
        if (id == u"hidden-files") {
            if (QStandardPaths::findExecutable(u"dolphin"_s).isEmpty())
                return unavailable(u"需要先安装 Dolphin 文件管理器"_s,u"Install Dolphin file manager"_s);
            if (auto hidden = plugins::hiddenFiles()) {
                SwitchState state;
                state.availability = Availability::Ready;
                state.on = *hidden ? Value::On : Value::Off;
                state.note = local(u"Dolphin 默认视图，重新打开目录生效。单独设置过的目录仍按原设置"_s,
                                   u"Dolphin default view. Reopen folders to apply. Per-folder settings take priority"_s);
                return state;
            }
            return unavailable(u"请检查 Dolphin 默认视图配置的读取权限"_s,u"Check access to Dolphin view settings"_s);
        }
        unsupported("Dolphin file extension switch");
        return unavailable(u"Dolphin 始终显示完整文件名，无法全局隐藏扩展名"_s,u"Dolphin always displays the complete filename"_s);
    }
    SwitchWrite write(const QString& id, const SwitchIntent& intent) override
    {
        const auto before = read(id);
        if (!before.ready()) return {false,false,before.note,before};
        bool on = intent.kind == Kind::On;
        int level = -1;
        bool accepted = true;
        if (id == u"volume") {
            auto target = SwitchAudio::targetOf(before.level,before.on == Value::Off,intent);
            if (!target) return {false,false,u"Invalid volume intent"_s,before};
            level = target->level;
            on = !target->muted;
            if (before.level != level) accepted = !run(u"pactl"_s,{u"set-sink-volume"_s,sink,QString::number(level)+u'%'}).isNull();
            if (accepted && (before.on == Value::On) != on)
                accepted = !run(u"pactl"_s,{u"set-sink-mute"_s,sink,on ? u"0"_s : u"1"_s}).isNull();
        } else if (!on && intent.kind != Kind::Off) return {false,false,u"Expected on or off"_s,before};
        else if ((before.on == Value::On) == on) return {true,false,{},before};
        else if (id == u"hidden-files") {
            if (!plugins::hiddenFiles(on))
                return {false,false,local(u"无法保存，请检查 Dolphin 默认视图的写入权限"_s,
                                          u"Check write access to Dolphin view settings"_s),before};
        } else if (id == u"theme") {
            accepted = !run(u"plasma-apply-colorscheme"_s,{on ? u"BreezeDark"_s : u"BreezeLight"_s}).isNull();
        } else {
            const auto set = [&](const QString& service,const QString& path,const QString& iface,const QString& key) {
                return ok(call(Bus::systemBus(),service,path,props,u"Set"_s,
                        {iface,key,QVariant::fromValue(QDBusVariant(on))},10000));
            };
            if (id == u"wlan") accepted = set(nm,nmPath,nm,u"WirelessEnabled"_s);
            else for (const auto& path : adapters) accepted &= set(blue,path,adapter,u"Powered"_s);
        }
        auto after = read(id);
        accepted &= after.ready() && after.on == (on ? Value::On : Value::Off) && (level < 0 || level == after.level);
        return {accepted,after != before,accepted ? QString() : local(u"设置未生效，请检查设备、硬件开关和系统授权"_s,
                u"Change failed. Check device, hardware switch and system permissions"_s),after};
    }
private slots:
    void radioChanged() { notify(u"bluetooth"_s); notify(u"wlan"_s); }
};
}
bool Inhibitor::hold(const QString& what)
{
    QDBusReply<QDBusUnixFileDescriptor> reply = call(Bus::systemBus(), login, loginPath, manager, u"Inhibit"_s,
        {what,u"LinuxShun"_s,u"Keep awake"_s,u"block"_s});
    fd = reply.value();
    return fd.isValid();
}
bool Inhibitor::holdScreen(bool on)
{
    if (on && !cookie) {
        QDBusReply<uint> reply = call(Bus::sessionBus(),saver,u"/ScreenSaver"_s,saver,u"Inhibit"_s,{u"LinuxShun"_s,u"Keep awake"_s});
        if (!reply.isValid()) return false;
        cookie = reply.value();
    } else if (!on && cookie) {
        if (!ok(call(Bus::sessionBus(),saver,u"/ScreenSaver"_s,saver,u"UnInhibit"_s,{cookie}))) return false;
        cookie = 0;
    }
    return true;
}
Inhibitor::~Inhibitor() { holdScreen(false); }
QString powerCommand(const QString& action)
{
    if (action == u"screen-off")
        return run(u"kscreen-doctor"_s,{u"--dpms"_s,u"off"_s}).isNull() ? u"Check KScreen and DPMS"_s : QString();
    QDBusMessage reply;
    if (action == u"lock")
        reply = call(Bus::sessionBus(),saver,u"/ScreenSaver"_s,saver,u"Lock"_s);
    else if (action == u"logout")
        reply = call(Bus::sessionBus(),u"org.kde.Shutdown"_s,u"/Shutdown"_s,u"org.kde.Shutdown"_s,u"logout"_s);
    else {
        static const QMap<QString,QString> methods{{u"sleep"_s,u"Suspend"_s},{u"hibernate"_s,u"Hibernate"_s},
            {u"restart"_s,u"Reboot"_s},{u"shutdown"_s,u"PowerOff"_s}};
        if (!methods.contains(action)) return u"Unknown power command"_s;
        reply = call(Bus::systemBus(),login,loginPath,manager,methods[action],{true},12000);
    }
    return ok(reply) ? QString() : reply.errorName() + u" – check system permissions and session services";
}
SwitchBackends systemSwitchBackends(const QString&)
{
    qDBusRegisterMetaType<Interfaces>();
    qDBusRegisterMetaType<Objects>();
    SwitchBackends backends;
    backends.push_back(std::make_unique<Controls>());
    backends.push_back(std::make_unique<SwitchKeepAwake>([] { return QDateTime::currentDateTime(); },
        std::make_unique<LidOverride>(std::make_unique<Lid>(),QString())));
    return backends;
}
}
#include "Switches.moc"
