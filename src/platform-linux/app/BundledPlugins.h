#pragma once
#include "Catalog.h"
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
    if (bin != prefix + u"/bin"_s || id.isEmpty() || id.contains(u'/') || id == u"." || id == u".."
        || directory != prefix + u"/share/linuxshun/plugins/"_s + id || !file(directory + u"/plugin.json"_s)
        || name.isEmpty() || name != QFileInfo(name).fileName()) return {};
    for (const auto& base : {prefix + u"/lib/linuxshun/plugins/"_s + id, bin}) {
        const auto path = base + u'/' + name;
        if (file(path) && QFileInfo(path).isExecutable()) return path;
    }
    return {};
}

inline QString executable(const Entry& e)
{
    if (e.source != Entry::Source::Bundled || !e.manifest || !e.manifest->runtime) return {};
    const auto& runtime = *e.manifest->runtime;
    return runtime.program == Program::Exe ? program(e.dir, e.id, runtime.programPath) : QString();
}
}
