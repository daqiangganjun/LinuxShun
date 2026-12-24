#pragma once
#include <QFileInfo>
#include <string_view>

namespace ws::linuxMounts {
inline bool same(std::wstring_view first, std::wstring_view second) { return first == second; }
inline bool linked(std::wstring_view path, std::wstring_view parent = {})
{
    while (path.size() > parent.size()) {
        if (QFileInfo(QString::fromWCharArray(path.data(), path.size())).isSymLink()) return true;
        auto slash = path.rfind(L'/');
        if (slash == std::wstring_view::npos) break;
        path = path.substr(0, slash);
    }
    return false;
}
}
