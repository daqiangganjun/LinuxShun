#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <QSaveFile>
#include <QStandardPaths>
#include <sys/xattr.h>
#include <optional>

namespace ws::plugins {
// Dolphin 25.12 的 ViewProperties::loadProperties 优先用 .directory 中已有的视图组，
// 否则用目录扩展属性。仅更新默认视图这一个键，保留 KConfig 的其他字段和转义。
inline std::optional<bool> hiddenFiles(std::optional<bool> change = {})
{
    using namespace Qt::StringLiterals;
    const auto root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                      + u"/dolphin/view_properties/global";
    const auto native = QFile::encodeName(root);
    const char* key = "user.kde.fm.viewproperties#1";
    if (QFileInfo(root).isSymLink()) return {};
    QFile file(root+u"/.directory");
    if (QFileInfo(file).isSymLink() || (file.exists() && (!file.open(QIODevice::ReadOnly) || file.size() > 65536))) return {};
    QByteArray content = file.isOpen() ? file.readAll() : QByteArray();
    bool attribute = false;
    if (!content.contains("[Settings]") && !content.contains("[Dolphin]")) {
        QByteArray meta(65536,Qt::Uninitialized);
        auto size = lgetxattr(native.constData(),key,meta.data(),meta.size());
        if (size > 0) {
            attribute = true;
            content = meta.left(size);
        } else if (size < 0 && errno != ENOENT && errno != ENODATA && errno != ENOTSUP) return {};
    }
    auto lines = content.split('\n');
    int section = lines.indexOf("[Settings]");
    int row = -1;
    if (section >= 0) {
        for (int i = section+1; i < lines.size() && !lines[i].startsWith('['); ++i)
            if (lines[i].startsWith("HiddenFilesShown=")) row = i;
    }
    if (!change) return row >= 0 && lines[row].trimmed() == "HiddenFilesShown=true";
    auto setting = *change ? QByteArray("HiddenFilesShown=true") : QByteArray("HiddenFilesShown=false");
    if (row >= 0) lines[row] = setting;
    else if (section >= 0) lines.insert(section+1,setting);
    else lines << "[Settings]" << setting << "";
    if (!lines.contains("[Dolphin]")) lines << "[Dolphin]" << "Version=4" << "";
    auto data = lines.join('\n');
    if (attribute) {
        if (lsetxattr(native.constData(),key,data.data(),data.size(),XATTR_REPLACE)) return {};
    } else {
        if (!QDir().mkpath(root)) return {};
        QSaveFile out(file.fileName());
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) return {};
    }
    return change;
}
}
