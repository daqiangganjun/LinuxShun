#pragma once
#include "Catalog.h"
#include "../sandbox/Official.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace ws::plugin::bundled {
using namespace Qt::StringLiterals;

inline bool file(const QString& path)
{
    const QFileInfo info(path);
    return info.isFile() && info.canonicalFilePath() == path;
}

inline QString root()
{
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + u"/../share/linuxshun/plugins"_s);
}

inline QString program(const QString& directory, const QString& id, const QString& name)
{
    const auto bin = QCoreApplication::applicationDirPath();
    const auto prefix = QDir::cleanPath(bin + u"/.."_s);
    if (id.isEmpty() || id.contains(u'/') || id == u"." || id == u".." || name.isEmpty() || name != QFileInfo(name).fileName()) return {};
    if (bin != prefix + u"/bin"_s || directory != prefix + u"/share/linuxshun/plugins/"_s + id) {
        // 用户目录里的官方插件：程序就在插件目录里，每次启动前对照签名列表。
        const auto path = directory + u'/' + name;
        return officialPluginId(id) && QFileInfo(directory).fileName() == id && official::verified(directory, id)
                && QFileInfo(path).isExecutable() ? path : QString(); // 主目录本身可能经过链接，verified 只管目录里面
    }
    if (!file(directory + u"/plugin.json"_s)) return {};
    for (const auto& base : {prefix + u"/lib/linuxshun/plugins/"_s + id, bin}) {
        const auto path = base + u'/' + name;
        if (file(path) && QFileInfo(path).isExecutable()) return path;
    }
    return {};
}

inline QString executable(const Entry& e)
{
    if (!e.trusted() || !e.manifest || !e.manifest->runtime) return {};
    const auto& runtime = *e.manifest->runtime;
    return runtime.program == Program::Exe ? program(e.dir, e.id, runtime.programPath) : QString();
}
}
