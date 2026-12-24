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

using namespace Qt::StringLiterals;
namespace ws::plugin::sandbox {
namespace {
bool inside(const QString& path, const QString& folder)
{
    return path == folder || path.startsWith(folder.endsWith(u'/') ? folder : folder + u'/');
}

// 清单按 Windows 的写法声明个人文件夹，只认这几个，其余当作说明文字。
QString knownFolder(QString path)
{
    using P = QStandardPaths;
    static const std::pair<QStringView, P::StandardLocation> folders[] {{u"documents", P::DocumentsLocation},
        {u"downloads", P::DownloadLocation}, {u"desktop", P::DesktopLocation}, {u"pictures", P::PicturesLocation},
        {u"music", P::MusicLocation}, {u"videos", P::MoviesLocation}};
    path.replace(u'\\', u'/');
    if (path.contains(u'*') || !path.startsWith(u"%USERPROFILE%/"_s, Qt::CaseInsensitive)) return {};
    const auto rest = path.mid(14);
    const auto first = rest.section(u'/', 0, 0).toLower();
    const auto found = std::ranges::find(folders, first, &std::pair<QStringView, P::StandardLocation>::first);
    return found == std::end(folders) ? QString() : QDir::cleanPath(P::writableLocation(found->second) + rest.mid(first.size()));
}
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
        u"/root", u"/var", u"/snap", u"/run", u"/tmp"};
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
    for (const QString& declared : manifest.permissions.readPaths)
        if (const auto path = knownFolder(declared); !path.isEmpty() && QFileInfo::exists(path)) grant(path, false);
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
    static const QRegularExpression ports(u"^\\s*(TCP|UDP)\\s+(\\d{1,5})(?:\\s*-\\s*(\\d{1,5}))?\\s*$"_s, QRegularExpression::CaseInsensitiveOption);
    bool anyTcp = allowed.listens.isEmpty();
    for (const QString& declared : allowed.listens) {
        const auto m = ports.match(declared);
        const auto first = m.captured(2).toUInt();
        const auto last = m.captured(3).isEmpty() ? first : m.captured(3).toUInt();
        if (!m.hasMatch() || last < first || last > 65535 || last - first > 1000) anyTcp = true;
        else if (m.captured(1).compare(u"TCP", Qt::CaseInsensitive) == 0) policy.tcpPorts.append({quint16(first), quint16(last)});
    }
    if (anyTcp) policy.tcpPorts.clear();
    else if (policy.tcpPorts.isEmpty()) policy.tcpPorts.append({0, 0}); // 只声明了 UDP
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
    // 只有软件包装的程序。用户可写的位置，插件可能也写得进去。
    return inside(real, u"/usr"_s) || inside(real, u"/opt"_s) ? QString() : u"插件只能打开系统里安装的程序"_s;
}
}
