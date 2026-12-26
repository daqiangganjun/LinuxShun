// Nautilus 的右键“脚本”子菜单（~/.local/share/nautilus/scripts/），只增删带本程序标记的文件，不装扩展。
// 在 Nautilus 50 上验证过。已知缺：脚本不能按文件类型过滤，只能放在“脚本”子菜单里，不能指定图标。
#include "desktop/FileManager.h"
#include "GSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QMap>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto marker = QByteArrayLiteral("#!/bin/sh\n# X-LinuxShun-PluginMenu=1\n");

QString scripts()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/nautilus/scripts"_s;
}
QByteArray quoted(const QString& text)
{
    return "'" + QString(text).replace(u'\'', u"'\\''"_s).toUtf8() + "'";
}
bool managed(const QString& file, QByteArray* data)
{
    const QFileInfo info(file);
    QFile existing(file);
    if (info.isSymLink() || !info.isFile() || info.size() > 65536 || !existing.open(QIODevice::ReadOnly)) return false;
    *data = existing.readAll();
    return data->startsWith(marker);
}
QByteArray script(const MenuEntry& entry)
{
    QByteArray body = marker + "paths=$NAUTILUS_SCRIPT_SELECTED_FILE_PATHS\n";
    // 在文件夹空白处启动时没有选中项，文件夹类命令用当前目录。
    if (entry.mimeTypes.contains(u"inode/directory"_s)) body += "[ -n \"$paths\" ] || paths=$PWD\n";
    body += "[ -n \"$paths\" ] || exit 0\nIFS='\n'\nset -f\nset -- $paths\nexec";
    for (const auto& part : entry.command) body += ' ' + quoted(part);
    body += entry.maxItems == 1 ? " \"$1\"\n" : " \"$@\"\n";
    return body;
}

class Nautilus final : public FileManager {
    Q_OBJECT
public:
    Nautilus()
    {
        if (!QStandardPaths::findExecutable(u"nautilus"_s).isEmpty() || QFileInfo(scripts()).isDir())
            m_support = {State::Ready, "ok", {}};
        else m_support = {State::Unsupported, "no-nautilus", u"需要先安装 Nautilus（“文件”）。"_s};
    }
    const char* name() const override { return "nautilus"; }
    Support support() const override { return m_support; }

    bool syncMenus(const QList<MenuEntry>& entries) override
    {
        const QDir dir(scripts());
        const bool chinese = QLocale().language() == QLocale::Chinese;
        QMap<QString, QByteArray> wanted;
        for (const auto& entry : entries) {
            auto name = chinese || entry.english.isEmpty() ? entry.title : entry.english;
            name.replace(u'/', u'／').replace(u'\n', u' ');
            if (name.isEmpty() || name.startsWith(u'.') || entry.command.isEmpty()) return false;
            for (int n = 2; wanted.contains(name); ++n) name += u' ' + QString::number(n);
            wanted.insert(name, script(entry));
        }
        if (!wanted.isEmpty() && !dir.mkpath(u"."_s)) return false;
        bool ok = true;
        for (const auto& name : dir.entryList(QDir::Files | QDir::NoSymLinks)) {
            QByteArray bytes;
            if (!wanted.contains(name) && managed(dir.filePath(name), &bytes)) ok &= QFile::remove(dir.filePath(name));
        }
        for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
            const auto path = dir.filePath(it.key());
            QByteArray bytes;
            if (QFileInfo(path).isSymLink() || (QFileInfo::exists(path) && !managed(path, &bytes))) { ok = false; continue; }
            if (bytes == it.value()) continue;
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(it.value()) != it.value().size()
                || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner) || !file.commit()) ok = false;
        }
        return ok;
    }

    bool owns(const WindowInfo& window) const override { return window.app == u"org.gnome.Nautilus"; }

    std::optional<bool> showHidden(std::optional<bool> change) override
    {
        constexpr auto schema = "org.gtk.gtk4.Settings.FileChooser";
        const auto settings = gnome::settingsFor(schema, "show-hidden");
        if (!settings) return {};
        if (!change) return g_settings_get_boolean(settings.get(), "show-hidden");
        if (!g_settings_set_boolean(settings.get(), "show-hidden", *change)) return {};
        g_settings_sync();
        return change;
    }
private:
    Support m_support;
};
}
std::unique_ptr<FileManager> makeNautilus() { return std::make_unique<Nautilus>(); }
}
#include "Nautilus.moc"
