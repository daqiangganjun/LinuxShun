#pragma once
#include "Unc.h"
#include "Win32Util.h"
#include <QDir>

namespace ws {
inline bool onNetwork(std::wstring_view path) { return unc::isUnc(path); }
inline std::wstring normalizePath(const QString& path)
{
    return path.isEmpty() ? std::wstring() : QDir::cleanPath(path).toStdWString();
}
// Linux 配置路径没有经过 Windows ANSI 代码页。
inline QString ungarbledPath(const QString& path) { return path; }
}
