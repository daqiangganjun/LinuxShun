#pragma once
#include "RemoteFs.h"
#include "Unc.h"
#include "Win32Util.h"
#include <QDir>

namespace ws {
inline bool onNetwork(std::wstring_view path) { return unc::isUnc(path); }
inline std::wstring normalizePath(const QString& path)
{
    if (path.isEmpty()) return {};
    const auto smb = net::fromSmbUrl(path.toStdWString());
    if (const auto text = smb.empty() ? path.trimmed().toStdWString() : smb; unc::isUnc(text)) return unc::canonicalRoot(text);
    return QDir::cleanPath(path).toStdWString();
}
// Linux 配置路径没有经过 Windows ANSI 代码页。
inline QString ungarbledPath(const QString& path) { return path; }
}
