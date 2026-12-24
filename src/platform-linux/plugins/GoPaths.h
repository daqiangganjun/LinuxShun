#pragma once
#include <QDir>
#include <QStandardPaths>

namespace ws::plugins {
inline QString expandPath(const QString& path)
{
    using P = QStandardPaths;
    static const std::pair<QStringView,P::StandardLocation> dirs[] {
        {u"%XDG_DOWNLOAD_DIR%",P::DownloadLocation}, {u"%XDG_DESKTOP_DIR%",P::DesktopLocation},
        {u"%XDG_DOCUMENTS_DIR%",P::DocumentsLocation}, {u"%XDG_PICTURES_DIR%",P::PicturesLocation},
        {u"%XDG_DATA_HOME%",P::GenericDataLocation}, {u"%XDG_CONFIG_HOME%",P::GenericConfigLocation},
        {u"%TMPDIR%",P::TempLocation}
    };
    for (auto [key,location] : dirs)
        if (path.startsWith(key) && (path.size() == key.size() || path[key.size()] == u'/'))
            return QDir::cleanPath(P::writableLocation(location) + path.mid(key.size()));
    return path;
}
}
