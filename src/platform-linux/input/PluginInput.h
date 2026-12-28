#pragma once
// 插件这一端：经插件自己的标准输入输出（宿主工具 input）使用统一的键鼠授权。
// 官方和第三方插件走同一条路：清单声明 input:keyboard / input:pointer，用户同意后才放行。
#include "InputBroker.h"

#include "Host.h"

#include <QJsonObject>

namespace ws::input {

class PluginInput : public QObject {
    Q_OBJECT
public:
    struct Environment {
        std::function<QStringList(const QString& id)> confirmed; // 用户同意过的权限名
        std::function<QJsonObject(const QString& id)> settings;
        // 鼠标手势“允许手势按键”“允许鼠标动作”两个开关。
        std::function<void(const QString& id, bool on)> setSwitches;
        std::function<QString()> language;
        QString file; // 其余插件的开关记在这里
    };
    PluginInput(plugin::Host& host, InputBroker& broker, Environment environment, QObject* parent = nullptr);

    plugin::Host::AppTool tool();
    void attach(const QString& id, quint32 pid);

private:
    plugin::Host& m_host;
    InputBroker& m_broker;
    const Environment m_environment;
};

}
