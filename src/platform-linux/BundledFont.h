#pragma once
#include <QCoreApplication>
#include <QDir>

namespace ws {
inline QString bundledFont()
{
    const QString dir=QCoreApplication::applicationDirPath();
    const bool plugin=dir.left(dir.lastIndexOf(u'/')).endsWith(u"/lib/linuxshun/plugins");
    const auto prefix=dir+(plugin ? QStringLiteral("/../../../..") : QStringLiteral("/.."));
    return QDir::cleanPath(prefix+QStringLiteral("/share/linuxshun/fonts/AlibabaPuHuiTi-3-55-Regular.ttf"));
}
}
