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
// 只来自两处：用户在插件设置里选的文件夹和文件，清单点名、用户又勾选了的个人文件夹。
// settings 只含用户设过的值，不含清单的默认值。
Access accessFor(const Manifest& manifest, const QJsonObject& settings, const QString& dataRoot);
// 用户在界面上选定的位置记在宿主一侧。设置里的值和它不一致就不放行，防止插件借改设置给自己授权。
void rememberChoice(const QString& dataRoot, const QString& id, const QString& key, const QString& path);
// 清单要读写文件、自己又没有文件夹设置的插件，由 LinuxShun 在卡片上补一项。
inline constexpr QStringView kExtraFolder = u"@folder";
bool needsExtraFolder(const Manifest& manifest);
QString extraFolder(const QString& dataRoot, const QString& id);
void forgetChoices(const QString& dataRoot, const QString& id);

// 清单在 files:read 里点名的个人文件夹（文档、图片等）。默认不开放，逐个由用户勾选。
struct NamedFolder {
    QString key; // 统一写法，如 "pictures/Screenshots"
    QString path;
};
QList<NamedFolder> namedFolders(const Manifest& manifest);
// 记进“已同意”名单的标记，表示问过了，不表示同意。新版本多点名一个，就要再问一次。
QStringList folderNames(const Manifest& manifest);
inline constexpr QStringView kFolderName = u"files:read/";
bool folderAllowed(const QString& dataRoot, const QString& id, const QString& key);
void allowFolder(const QString& dataRoot, const QString& id, const QString& key, bool on);

// 清单声明要监听的端口。
struct Ports {
    QList<std::pair<quint16, quint16>> tcp;
    bool anyTcp = false; // 没写清楚，限制不了
    bool udp = false;
};
Ports portsOf(const Permissions& permissions);
// 准备一次启动。失败时 error 说明原因，调用者不得改用别的方式运行。
bool configure(const Entry& entry, const QJsonObject& settings, const QString& dataRoot, const QString& dataDir,
    Policy& policy, Command& command, QString* error);
// 插件让宿主打开的目标能否在沙箱外打开。空表示可以。
QString openProblem(const Entry& entry, const QString& dataDir, const QString& target, const QString& args, const QString& cwd);

}
