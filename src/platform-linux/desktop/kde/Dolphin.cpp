#include "desktop/FileManager.h"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <sys/xattr.h>

#include <cerrno>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto marker = QByteArrayLiteral("[Desktop Entry]\nType=Service\nX-LinuxShun-PluginMenu=1\n");
const auto prefix = u"linuxshun-plugin-"_s;

QString menus() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/kio/servicemenus"_s; }
QString escape(QString value)
{
    return value.replace(u'\n', u' ').replace(u'\r', u' ').replace(u'\\', u"\\\\"_s);
}
bool managed(const QString& file, QByteArray* data)
{
    const QFileInfo info(file);
    QFile existing(file);
    if (info.isSymLink() || !info.isFile() || info.size() > 65536 || !existing.open(QIODevice::ReadOnly)) return false;
    *data = existing.readAll();
    return data->startsWith(marker);
}
QByteArray serviceMenu(const MenuEntry& entry)
{
    const auto program = entry.command.value(0);
    auto quoted = program;
    for (const auto c : {u'\\', u'"', u'$', u'`'}) quoted.replace(c, u'\\' + QString(c));
    quoted = escape(quoted.replace(u'%', u"%%"_s));
    const auto body = u"MimeType=%1;\nActions=%2;\nX-KDE-Protocols=file\nX-KDE-Priority=TopLevel\n"
                      "X-KDE-MaxNumberOfUrls=%3\nTryExec=%4\n[Desktop Action %2]\nName=%5\nName[en]=%6\n"
                      "Icon=%7\nExec=\"%8\" %9 %10\n"_s
        .arg(entry.mimeTypes.join(u';'), prefix + entry.id, QString::number(entry.maxItems), escape(program),
             escape(entry.title), escape(entry.english), entry.icon, quoted, entry.command.mid(1).join(u' '),
             entry.maxItems == 1 ? u"%f"_s : u"%F"_s);
    return marker + body.toUtf8();
}

class Dolphin final : public FileManager {
    Q_OBJECT
public:
    Dolphin()
    {
        // 菜单目录还在时，即使卸掉了 Dolphin 也要能清掉自己写过的菜单。
        if (!QStandardPaths::findExecutable(u"dolphin"_s).isEmpty() || QFileInfo(menus()).isDir())
            m_support = {State::Ready, "ok", {}};
        else m_support = {State::Unsupported, "no-dolphin", u"需要先安装 Dolphin 文件管理器。"_s};
    }
    const char* name() const override { return "dolphin"; }
    Support support() const override { return m_support; }

    bool syncMenus(const QList<MenuEntry>& entries) override
    {
        const QDir dir(menus());
        QMap<QString, QByteArray> wanted;
        for (const auto& entry : entries) {
            const auto program = entry.command.value(0);
            if (program.contains(u'\n') || program.contains(u'\r')) return false;
            wanted.insert(prefix + entry.id + u".desktop", serviceMenu(entry));
        }
        if (!wanted.isEmpty() && !dir.mkpath(u"."_s)) return false;
        bool ok = true;
        for (const auto& name : dir.entryList({prefix + u"*.desktop"_s}, QDir::Files | QDir::NoSymLinks)) {
            if (wanted.contains(name)) continue;
            const auto path = dir.filePath(name);
            QByteArray bytes;
            if (managed(path, &bytes)) ok &= QFile::remove(path);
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

    bool owns(const WindowInfo& window) const override { return window.app == u"org.kde.dolphin" || window.app == u"dolphin"; }

    // Dolphin 25.12 的 ViewProperties::loadProperties 优先用 .directory 中已有的视图组，
    // 否则用目录扩展属性。仅更新默认视图这一个键，保留 KConfig 的其他字段和转义。
    std::optional<bool> showHidden(std::optional<bool> change) override
    {
        const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                             + u"/dolphin/view_properties/global"_s;
        const auto native = QFile::encodeName(root);
        const char* key = "user.kde.fm.viewproperties#1";
        if (QFileInfo(root).isSymLink()) return {};
        QFile file(root + u"/.directory"_s);
        if (QFileInfo(file).isSymLink() || (file.exists() && (!file.open(QIODevice::ReadOnly) || file.size() > 65536)))
            return {};
        QByteArray content = file.isOpen() ? file.readAll() : QByteArray();
        bool attribute = false;
        if (!content.contains("[Settings]") && !content.contains("[Dolphin]")) {
            QByteArray meta(65536, Qt::Uninitialized);
            auto size = lgetxattr(native.constData(), key, meta.data(), meta.size());
            if (size > 0) {
                attribute = true;
                content = meta.left(size);
            } else if (size < 0 && errno != ENOENT && errno != ENODATA && errno != ENOTSUP) return {};
        }
        auto lines = content.split('\n');
        int section = lines.indexOf("[Settings]");
        int row = -1;
        if (section >= 0) {
            for (int i = section + 1; i < lines.size() && !lines[i].startsWith('['); ++i)
                if (lines[i].startsWith("HiddenFilesShown=")) row = i;
        }
        if (!change) return row >= 0 && lines[row].trimmed() == "HiddenFilesShown=true";
        auto setting = *change ? QByteArray("HiddenFilesShown=true") : QByteArray("HiddenFilesShown=false");
        if (row >= 0) lines[row] = setting;
        else if (section >= 0) lines.insert(section + 1, setting);
        else lines << "[Settings]" << setting << "";
        if (!lines.contains("[Dolphin]")) lines << "[Dolphin]" << "Version=4" << "";
        auto data = lines.join('\n');
        if (attribute) {
            if (lsetxattr(native.constData(), key, data.data(), data.size(), XATTR_REPLACE)) return {};
        } else {
            if (!QDir().mkpath(root)) return {};
            QSaveFile out(file.fileName());
            if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) return {};
        }
        return change;
    }
private:
    Support m_support;
};
}
std::unique_ptr<FileManager> makeDolphin() { return std::make_unique<Dolphin>(); }
}
#include "Dolphin.moc"
