#include "PluginInput.h"

#include <QSettings>

using namespace Qt::StringLiterals;
namespace ws::input {
namespace {
const QString gesturesPlugin = u"linuxshun.gestures"_s;
const QString capturePlugin = u"linuxshun.capture"_s;
const QString mainProgram = u"linuxshun.paste"_s; // 主程序自己的使用者编号

mcp::ToolResult failed(const QString& code, const QString& reason = {})
{
    mcp::ToolResult result;
    result.isError = true;
    result.errorText = reason.isEmpty() ? code : code + u": "_s + reason;
    return result;
}

Access declared(const plugin::Permissions& permissions)
{
    return {permissions.has(plugin::Permission::InputKeyboard), permissions.has(plugin::Permission::InputPointer)};
}
}

PluginInput::PluginInput(plugin::Host& host, InputBroker& broker, Environment environment, QObject* parent)
    : QObject(parent), m_host(host), m_broker(broker), m_environment(std::move(environment))
{
    connect(&m_host, &plugin::Host::processStarted, this, &PluginInput::attach);
    connect(&m_host, &plugin::Host::processExited, this, [this](const QString& id) {
        if (id != mainProgram) m_broker.detach(id);
    });
}

void PluginInput::attach(const QString& id, quint32 pid)
{
    const auto* entry = m_host.catalog().find(id);
    if (!entry || !entry->manifest || id == mainProgram) return;
    const auto kinds = declared(entry->manifest->permissions);
    if (!kinds.keyboard && !kinds.pointer) return;
    const bool official = entry->trusted(); // 随包，或与插件库签名一致的官方插件
    Policy policy;
    policy.kinds = kinds;
    policy.official = official;
    // 用户对这个插件当前声明的权限的同意。官方插件启用即视为同意。
    const auto consented = [this, id, official](const QString& permission) {
        return official || m_environment.confirmed(id).contains(permission);
    };
    const auto file = m_environment.file;
    const auto key = u"Allowed/"_s + id;
    // 长截图只要滚轮：用户点“自动滚动”即视为允许。其余的默认按启用时的同意。
    const bool byDefault = id != capturePlugin;
    std::function<bool()> on = [file, key, byDefault] { return QSettings(file, QSettings::IniFormat).value(key, byDefault).toBool(); };
    if (id == gesturesPlugin && official) {
        // 两个开关就是许可，状态页的开关同时改两项。
        policy.access = [this, id, kinds] {
            const auto values = m_environment.settings(id);
            return Access {kinds.keyboard && values.value(u"keyboard"_s).toBool(), kinds.pointer && values.value(u"pointer"_s).toBool()};
        };
        policy.allow = [this, id](bool allow) {
            m_environment.setSwitches(id, allow);
            if (allow) m_broker.connectInput();
        };
    } else {
        policy.access = [kinds, consented, on] {
            const bool allowed = on();
            return Access {allowed && kinds.keyboard && consented(u"input:keyboard"_s),
                           allowed && kinds.pointer && consented(u"input:pointer"_s)};
        };
        policy.allow = [file, key](bool allow) { QSettings(file, QSettings::IniFormat).setValue(key, allow); };
        if (id == capturePlugin)
            policy.consent = [file, key] {
                QSettings stored(file, QSettings::IniFormat);
                if (!stored.contains(key)) stored.setValue(key, true);
            };
    }
    m_broker.attach(id, entry->manifest->name.pick(m_environment.language()), pid, std::move(policy));
}

plugin::Host::AppTool PluginInput::tool()
{
    // has() 对组合值是“任一”；按键还是鼠标由代理逐次判断。
    const auto either = plugin::Permission(unsigned(plugin::Permission::InputKeyboard) | unsigned(plugin::Permission::InputPointer));
    return {u"input"_s, either,
        [this](const QString& owner, const QString&, const QJsonObject& arguments, std::function<void(mcp::ToolResult)> done) {
            if (owner == mainProgram) return done(failed(u"not-allowed"_s));
            QJsonObject data;
            auto code = m_broker.perform(owner, arguments, &data);
            if (code == u"unknown-client") {
                attach(owner, m_host.state(owner).pid);
                code = m_broker.perform(owner, arguments, &data);
            }
            if (!code.isEmpty()) return done(failed(code, data.value(u"reason"_s).toString()));
            mcp::ToolResult result;
            result.structured = data;
            done(std::move(result));
        }};
}
}
