#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFile>

namespace ws {
inline QString bundledFont()
{
    const QString dir=QCoreApplication::applicationDirPath();
    const bool plugin=dir.left(dir.lastIndexOf(u'/')).endsWith(u"/lib/linuxshun/plugins");
    const auto prefix=dir+(plugin ? QStringLiteral("/../../../..") : QStringLiteral("/.."));
    const auto font=QStringLiteral("/share/linuxshun/fonts/AlibabaPuHuiTi-3-55-Regular.ttf");
    const auto own=QDir::cleanPath(prefix+font);
    if (QFile::exists(own)) return own;
    // 用户目录里的插件不在安装前缀下，宿主用 WS_APP_DIR 指出程序位置。
    const auto host=qEnvironmentVariable("WS_APP_DIR");
    return QDir::cleanPath((host.isEmpty() ? QStringLiteral("/usr") : host+QStringLiteral("/.."))+font);
}
}
