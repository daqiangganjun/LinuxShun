#pragma once
#include "Unc.h"
#include "Win32Util.h"
#include <QDir>

namespace ws {
inline bool onNetwork(std::wstring_view path) { return unc::isUnc(path); }
inline std::wstring normalizePath(const QString& path)
{
    const auto expanded = win32::expandEnvironment(QDir::toNativeSeparators(path.trimmed()).toStdWString());
    return QDir::cleanPath(QString::fromStdWString(expanded)).toStdWString();
}
// Linux 配置路径没有经过 Windows ANSI 代码页。
inline QString ungarbledPath(const QString& path) { return path; }
}
