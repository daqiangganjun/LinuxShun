#pragma once
// 从清单、用户同意的权限和设置算出一个插件能碰到什么。
#include "Catalog.h"
#include "Sandbox.h"
#include <QJsonObject>

namespace ws::plugin::sandbox {

struct Access {
    QList<Grant> grants;
    QList<std::pair<QString, QString>> refused; // 路径与原因
    bool operator==(const Access&) const = default;
};

// 空表示可以把这个文件夹或文件交给插件。own 是 LinuxShun 自己的数据目录。
QString grantProblem(const QString& path, const QString& own);
// 只来自两处：用户在插件设置里选的文件夹和文件，清单里写明的已知个人文件夹。
// settings 只含用户设过的值，不含清单的默认值。
Access accessFor(const Manifest& manifest, const QJsonObject& settings, const QString& dataRoot);
// 用户在界面上选定的位置记在宿主一侧。设置里的值和它不一致就不放行，防止插件借改设置给自己授权。
void rememberChoice(const QString& dataRoot, const QString& id, const QString& key, const QString& path);
// 清单要读写文件、自己又没有文件夹设置的插件，由 LinuxShun 在卡片上补一项。
inline constexpr QStringView kExtraFolder = u"@folder";
bool needsExtraFolder(const Manifest& manifest);
QString extraFolder(const QString& dataRoot, const QString& id);
void forgetChoices(const QString& dataRoot, const QString& id);
// 准备一次启动。失败时 error 说明原因，调用者不得改用别的方式运行。
bool configure(const Entry& entry, const QJsonObject& settings, const QString& dataRoot, const QString& dataDir,
    Policy& policy, Command& command, QString* error);
// 插件让宿主打开的目标能否在沙箱外打开。空表示可以。
QString openProblem(const Entry& entry, const QString& dataDir, const QString& target, const QString& args, const QString& cwd);

}
