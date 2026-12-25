#include "Access.h"
#include "Backends.h"
#include "Packages.h"
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;
namespace ws::plugin::sandbox {
namespace {
bool inside(const QString& path, const QString& folder)
{
    return path == folder || path.startsWith(folder.endsWith(u'/') ? folder : folder + u'/');
}

// 清单按 Windows 的写法点名个人文件夹，只认这几个，其余当作说明文字。
std::optional<NamedFolder> knownFolder(QString path)
{
    using P = QStandardPaths;
    static const std::pair<QStringView, P::StandardLocation> folders[] {{u"documents", P::DocumentsLocation},
        {u"downloads", P::DownloadLocation}, {u"desktop", P::DesktopLocation}, {u"pictures", P::PicturesLocation},
        {u"music", P::MusicLocation}, {u"videos", P::MoviesLocation}};
    path.replace(u'\\', u'/');
    if (path.contains(u'*') || !path.startsWith(u"%USERPROFILE%/"_s, Qt::CaseInsensitive)) return {};
    auto parts = path.mid(14).split(u'/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.contains(u".") || parts.contains(u"..")) return {};
    parts[0] = parts[0].toLower();
    const auto found = std::ranges::find(folders, parts[0], &std::pair<QStringView, P::StandardLocation>::first);
    if (found == std::end(folders)) return {};
    return NamedFolder {parts.join(u'/'), QDir::cleanPath((QStringList {P::writableLocation(found->second)} + parts.mid(1)).join(u'/'))};
}

QString allowedKey(const QString& id) { return id + u"/@read"_s; }
}

QList<NamedFolder> namedFolders(const Manifest& manifest)
{
    QList<NamedFolder> found;
    if (!manifest.runtime || officialPluginId(manifest.id)) return found;
    for (const QString& declared : manifest.permissions.readPaths) {
        const auto folder = knownFolder(declared);
        if (folder && std::ranges::none_of(found, [&](const NamedFolder& f) { return f.key == folder->key; })) found.append(*folder);
    }
    return found;
}

QStringList folderNames(const Manifest& manifest)
{
    QStringList names;
    for (const auto& folder : namedFolders(manifest)) names.append(kFolderName + folder.key);
    return names;
}

bool folderAllowed(const QString& dataRoot, const QString& id, const QString& key)
{
    return QSettings(dataRoot + u"/.access.ini"_s, QSettings::IniFormat).value(allowedKey(id)).toStringList().contains(key);
}

void allowFolder(const QString& dataRoot, const QString& id, const QString& key, bool on)
{
    QSettings record(dataRoot + u"/.access.ini"_s, QSettings::IniFormat);
    auto keys = record.value(allowedKey(id)).toStringList();
    keys.removeAll(key);
    if (on) keys.append(key);
    if (keys.isEmpty()) record.remove(allowedKey(id));
    else record.setValue(allowedKey(id), keys);
}

Ports portsOf(const Permissions& permissions)
{
    static const QRegularExpression form(u"^\\s*(TCP|UDP)\\s+(\\d{1,5})(?:\\s*-\\s*(\\d{1,5}))?\\s*$"_s, QRegularExpression::CaseInsensitiveOption);
    Ports ports;
    ports.anyTcp = ports.udp = permissions.listens.isEmpty();
    for (const QString& declared : permissions.listens) {
        const auto m = form.match(declared);
        const auto first = m.captured(2).toUInt();
        const auto last = m.captured(3).isEmpty() ? first : m.captured(3).toUInt();
        if (!m.hasMatch() || !first || last < first || last > 65535 || last - first > 1000) ports.anyTcp = ports.udp = true;
        else if (m.captured(1).compare(u"TCP", Qt::CaseInsensitive) == 0) ports.tcp.append({quint16(first), quint16(last)});
        else ports.udp = true;
    }
    return ports;
}

QString grantProblem(const QString& path, const QString& own)
{
    const QFileInfo info(path);
    if (!path.startsWith(u'/') || QDir::cleanPath(path) != path) return u"要用完整路径"_s;
    if (!info.exists()) return u"不存在"_s;
    if (info.canonicalFilePath() != path) return u"路径里有符号链接，请重新选择实际位置"_s;
    if (!info.isDir() && !info.isFile()) return u"不是文件夹或文件"_s;
    const auto home = QFileInfo(QDir::homePath()).canonicalFilePath();
    if (path == u"/" || inside(home, path)) return u"不能把整个主目录交给插件，请选择里面的文件夹"_s;
    if (!own.isEmpty() && (inside(path, own) || inside(own, path))) return u"这是 LinuxShun 自己的数据文件夹"_s;
    if (inside(path, home)) return path.at(home.size() + 1) == u'.' ? u"隐藏文件夹里可能有密钥和登录信息"_s : QString();
    static constexpr QStringView kSystem[] {u"/usr", u"/etc", u"/bin", u"/sbin", u"/lib", u"/lib64", u"/boot", u"/dev", u"/proc", u"/sys",
        u"/root", u"/var", u"/snap", u"/run", u"/tmp", u"/opt"};
    if (inside(path, u"/run/media"_s) && path.count(u'/') >= 4) return {};
    return std::ranges::any_of(kSystem, [&](QStringView folder) { return inside(path, folder.toString()); }) ? u"这是系统文件夹"_s : QString();
}

void rememberChoice(const QString& dataRoot, const QString& id, const QString& key, const QString& path)
{
    QSettings record(dataRoot + u"/.access.ini"_s, QSettings::IniFormat);
    if (path.isEmpty()) record.remove(id + u'/' + key);
    else record.setValue(id + u'/' + key, path);
}

void forgetChoices(const QString& dataRoot, const QString& id)
{
    QSettings(dataRoot + u"/.access.ini"_s, QSettings::IniFormat).remove(id);
}

bool needsExtraFolder(const Manifest& manifest)
{
    return manifest.runtime && !officialPluginId(manifest.id)
        && (manifest.permissions.has(Permission::FilesRead) || manifest.permissions.has(Permission::FilesWrite))
        && std::ranges::none_of(manifest.settings, [](const Setting& s) { return s.type == u"folder" || s.type == u"file"; });
}

QString extraFolder(const QString& dataRoot, const QString& id)
{
    return QSettings(dataRoot + u"/.access.ini"_s, QSettings::IniFormat).value(id + u'/' + kExtraFolder).toString();
}

Access accessFor(const Manifest& manifest, const QJsonObject& settings, const QString& dataRoot)
{
    Access access;
    const auto own = QFileInfo(dataRoot).absolutePath();
    const QSettings record(dataRoot + u"/.access.ini"_s, QSettings::IniFormat);
    const bool write = manifest.permissions.has(Permission::FilesWrite);
    if (!manifest.runtime || (!write && !manifest.permissions.has(Permission::FilesRead))) return access;
    const auto grant = [&](const QString& path, bool writable) {
        const auto same = std::ranges::find(access.grants, path, &Grant::path);
        if (same != access.grants.end()) same->write = same->write || writable;
        else if (const auto why = grantProblem(path, own); why.isEmpty()) access.grants.append({path, writable});
        else access.refused.append({path, why});
    };
    for (const Setting& setting : manifest.settings) {
        if (setting.type != u"folder" && setting.type != u"file") continue;
        const auto value = settings.value(setting.key).toString().trimmed();
        if (value.isEmpty()) continue;
        if (record.value(manifest.id + u'/' + setting.key).toString() != value) access.refused.append({value, u"请在插件设置里重新选择一次"_s});
        else grant(value.size() > 1 && value.endsWith(u'/') ? value.chopped(1) : value, write);
    }
    if (const auto extra = needsExtraFolder(manifest) ? extraFolder(dataRoot, manifest.id) : QString(); !extra.isEmpty()) grant(extra, write);
    const auto allowed = record.value(allowedKey(manifest.id)).toStringList();
    for (const auto& folder : namedFolders(manifest))
        if (allowed.contains(folder.key) && QFileInfo::exists(folder.path)) grant(folder.path, false);
    return access;
}

bool configure(const Entry& entry, const QJsonObject& settings, const QString& dataRoot, const QString& dataDir,
    Policy& policy, Command& command, QString* error)
{
    QString ignored;
    if (!error) error = &ignored;
    const auto fail = [&](const QString& why) { *error = why; return false; };
    if (!entry.manifest || !entry.manifest->runtime) return fail(u"插件没有要运行的程序"_s);
    if (const auto why = refusal(*entry.manifest); !why.isEmpty()) return fail(why);
    if (!available(error)) return false;
    const Manifest& manifest = *entry.manifest;
    const Runtime& runtime = *manifest.runtime;
    const Permissions& allowed = manifest.permissions;
    const auto* backend = backendFor(runtime.program, runtime.programPath);
    if (!backend) return fail(u"没有能运行它的环境"_s);
    policy.id = entry.id;
    policy.pluginDir = entry.dir;
    policy.dataDir = dataDir;
    policy.memoryMB = runtime.memoryMB;
    policy.network = allowed.has(Permission::Network);
    policy.listen = allowed.has(Permission::NetworkListen);
    // 子进程也关在同一个沙箱里，只有要求严格沙箱又没声明时才禁止。
    policy.processes = allowed.has(Permission::Processes) || runtime.sandbox != SandboxLevel::Strict;
    if (policy.listen) {
        const auto ports = portsOf(allowed);
        policy.udp = ports.udp;
        policy.tcpPorts = ports.tcp;
        policy.anyTcpPort = ports.anyTcp;
    }
    const auto access = accessFor(manifest, settings, dataRoot);
    policy.grants = access.grants;
    if (runtime.program == Program::Python) {
        const auto wanted = packages::wanted(entry.dir, error);
        if (!wanted) return false;
        if (!wanted->isEmpty()) {
            if (!packages::ready(dataRoot, entry.id, *wanted)) return fail(u"还没有安装它需要的 Python 包。请关掉再打开它的开关，同意后安装"_s);
            policy.packagesDir = packages::environment(dataRoot, entry.id);
        }
    }
    return backend->prepare(runtime, entry.dir, policy, command, error);
}

QString openProblem(const Entry& entry, const QString& dataDir, const QString& target, const QString& args, const QString& cwd)
{
    if (entry.source != Entry::Source::User || !entry.manifest) return {};
    const bool programs = entry.manifest->permissions.has(Permission::Processes);
    const auto needs = u"插件要启动程序，但没有声明“启动程序”权限"_s;
    // 零代码插件的命令写死在清单里，用户装之前就能看到。有自己进程的插件不能让宿主代它带参数启动程序。
    if (!args.isEmpty() || !cwd.isEmpty()) {
        if (!programs) return needs;
        return entry.manifest->runtime ? u"插件不能让 LinuxShun 在沙箱外带参数启动程序"_s : QString();
    }
    const QFileInfo info(target);
    const auto real = info.canonicalFilePath();
    if (!target.startsWith(u'/')) return programs && !entry.manifest->runtime ? QString() : u"插件只能打开完整路径"_s;
    if (real.isEmpty() || info.isDir()) return {};
    static constexpr QStringView kPrograms[] {u"application/x-executable", u"application/x-sharedlib", u"application/x-pie-executable",
        u"application/x-desktop", u"application/x-shellscript", u"application/x-java-archive", u"application/vnd.appimage",
        u"application/vnd.microsoft.portable-executable", u"application/x-ms-dos-executable", u"application/x-msi", u"application/x-bat",
        u"application/x-perl", u"text/x-python", u"application/x-ruby", u"application/x-awk", u"text/x-python3"};
    const auto type = QMimeDatabase().mimeTypeForFile(real);
    const bool runs = info.isExecutable() || std::ranges::any_of(kPrograms, [&](QStringView name) { return type.inherits(name.toString()); });
    if (!runs) return {};
    if (inside(real, QFileInfo(dataDir).canonicalFilePath()) || inside(real, QFileInfo(entry.dir).canonicalFilePath()))
        return u"插件自己的程序只能在沙箱里运行"_s;
    if (!programs) return needs;
    if (!inside(real, u"/usr"_s) && !inside(real, u"/opt"_s)) return u"插件只能打开系统里安装的程序"_s;
    return systemOwned(real) ? QString() : u"这个程序不归 root 所有，或者别人也能修改，插件不能打开它"_s;
}
}
