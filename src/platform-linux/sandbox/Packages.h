#pragma once
// Python 插件在 requirements.txt 里要的包，装进它自己的虚拟环境。
#include "Catalog.h"
#include <QObject>
#include <QStringList>
#include <functional>
#include <optional>

namespace ws::plugin::sandbox::packages {

// 规范化后的需求，没有文件时为空列表。写法超出“包名加版本”的一律拒绝。
std::optional<QStringList> wanted(const QString& pluginDir, QString* error);
QString environment(const QString& dataRoot, const QString& id);
bool ready(const QString& dataRoot, const QString& id, const QStringList& wanted);
// 联网安装，在只有网络和虚拟环境目录的沙箱里运行。done 的参数为空表示成功。
void install(const QString& dataRoot, const QString& id, const QString& pluginDir, const QStringList& wanted,
    QObject* context, std::function<void(const QString& error)> done);
bool missing(const QString& dataRoot, const Entry& entry); // 要装而没装
void remove(const QString& dataRoot, const QString& id);

}
