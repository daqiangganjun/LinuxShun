#include "PluginSettings.h"
#include "Vault.h"
#include <QThread>

using namespace Qt::StringLiterals;
namespace ws::plugins {
winshun::Json pluginSettings(const winshun::Json& input, const winshun::Json& manifest)
{
    winshun::Json::Object result;
    for (const auto& setting : manifest["settings"].toArray()) {
        const auto key = setting["key"].toString();
        if (key.empty()) continue;
        if (input.has(key.c_str())) result[key] = input[key.c_str()];
        else if (setting.has("default") && setting["type"].toString() != "password")
            result[key] = setting["default"];
    }
    return result;
}

// 只读宿主同一配置下的条目，绝不从 ini 补回密码。会阻塞，放到工作线程等。
bool readKey(const QString& ini, const QString& plugin, const QString& field, winshun::Json::Object& values)
{
    if (ini.isEmpty() || field.isEmpty() || plugin.contains(u'/') || field.contains(u'/')) return false;
    std::optional<QByteArray> secret;
    const std::unique_ptr<QThread> worker(QThread::create([&] {
        desktop::Support state;
        secret = vault::Vault().read(vault::prefix(ini) + u"plugin/" + plugin + u'/' + field, state);
        if (state.state != desktop::State::Ready) qWarning("Saved plugin password is unavailable (%s)", state.code);
    }));
    worker->start();
    worker->wait();
    if (!secret || secret->isEmpty()) return false;
    values[field.toStdString()] = secret->toStdString();
    return true;
}
}
