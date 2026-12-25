#include "Mounted.h"
#include "PosixPath.h"
#include "Unc.h"
#include "WebDav.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUrl>
#include <QXmlStreamReader>

#include "RemoteFs.h"

#include <algorithm>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <unistd.h>

namespace ws::mounted {
using namespace Qt::StringLiterals;

namespace {
struct State {
    std::mutex mutex;
    std::function<QByteArray()> source;
    std::vector<std::wstring> roots, away;
    int watch = -1; // 打开的挂载表，用 poll 得知变化，不必每次重读
    std::vector<Mount> known;
};
State& state()
{
    static auto* const s = new State;
    return *s;
}

QByteArray unescaped(QByteArray text)
{
    return text.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\");
}

std::vector<Mount> parse(const QByteArray& text)
{
    std::vector<Mount> mounts;
    for (const auto& line : text.split('\n')) {
        const auto words = line.split(' ');
        const auto separator = words.indexOf("-");
        if (separator < 6 || words.size() < separator + 3) continue;
        Mount m;
        m.point = posix::text(unescaped(words[4]).toStdString()).toStdWString();
        m.type = words[separator + 1].toStdString();
        m.network = networkType(words[separator + 1]);
        auto from = QString::fromUtf8(unescaped(words[separator + 2]));
        if (m.network && from.startsWith(u"//")) {
            if (const auto inner = QString::fromUtf8(unescaped(words[3])); inner != u"/") from += inner; // 只挂载了共享里的一个目录
            m.share = unc::canonical(from.toStdWString());
        } else if (m.network && from.startsWith(u"http")) {
            m.share = webdav::uncFromUrl(from.toStdWString());
        }
        std::erase_if(mounts, [&](const Mount& below) { return below.point == m.point; }); // 后挂载的盖住先挂载的
        mounts.push_back(std::move(m));
    }
    return mounts;
}

const std::vector<Mount>& current(State& s) // mutex
{
    if (s.source) return s.known = parse(s.source());
    if (s.watch < 0) {
        s.watch = ::open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    } else {
        pollfd changed {s.watch, POLLPRI, 0};
        if (::poll(&changed, 1, 0) == 0) return s.known;
    }
    QByteArray text;
    char buffer[65536];
    if (s.watch >= 0 && ::lseek(s.watch, 0, SEEK_SET) == 0)
        for (ssize_t n; (n = ::read(s.watch, buffer, sizeof buffer)) > 0;) text.append(buffer, n);
    return s.known = parse(text);
}

const Mount* find(const std::vector<Mount>& mounts, std::wstring_view path)
{
    const Mount* best = nullptr;
    for (const auto& m : mounts)
        if (posix::under(path, m.point) && (!best || m.point.size() >= best->point.size())) best = &m;
    return best;
}
bool holds(const std::vector<std::wstring>& roots, std::wstring_view path)
{
    return std::ranges::any_of(roots, [&](const auto& root) { return posix::under(path, root); });
}
}

bool networkType(const QByteArray& type)
{
    if (type.startsWith("nfs") || type == "cifs" || type == "smb3" || type == "smbfs" || type == "ceph" || type == "afs"
        || type == "9p" || type == "davfs" || type == "glusterfs" || type == "ncpfs")
        return true;
    // 其余 fuse 程序（压缩包、加密目录、AppImage、NTFS）访问的是本机数据。
    static constexpr const char* remote[] {"fuse.sshfs", "fuse.rclone", "fuse.davfs", "fuse.davfs2", "fuse.kio-fuse",
        "fuse.gvfsd-fuse", "fuse.curlftpfs", "fuse.s3fs", "fuse.glusterfs", "fuse.cifs", "fuse.smbnetfs", "fuse.juicefs",
        "fuse.goofys", "fuse.gcsfuse", "fuse.ceph", "fuse.mergerfs-remote", "fuse.onedriver", "fuse.google-drive-ocamlfuse"};
    return std::ranges::any_of(remote, [&](const char* t) { return type == t; });
}

std::vector<Mount> table()
{
    std::lock_guard lock(state().mutex);
    return current(state());
}

void setTable(std::function<QByteArray()> source)
{
    std::lock_guard lock(state().mutex);
    state().source = std::move(source);
    if (state().watch >= 0) ::close(std::exchange(state().watch, -1));
}

std::optional<Mount> of(std::wstring_view path)
{
    std::lock_guard lock(state().mutex);
    const auto* const mount = find(current(state()), path);
    return mount ? std::optional(*mount) : std::nullopt;
}

void setRoots(std::vector<std::wstring> roots)
{
    std::lock_guard lock(state().mutex);
    state().roots = std::move(roots);
}

bool network(std::wstring_view path)
{
    if (!path.starts_with(L'/')) return false;
    std::lock_guard lock(state().mutex);
    if (holds(state().roots, path)) return true;
    const auto* const mount = find(current(state()), path);
    return mount && mount->network;
}

bool detached(std::wstring_view path)
{
    std::lock_guard lock(state().mutex);
    if (!holds(state().roots, path)) return false;
    const auto* const mount = find(current(state()), path);
    return !mount || !mount->network;
}

std::wstring lane(std::wstring_view path)
{
    if (!path.starts_with(L'/')) return {};
    std::lock_guard lock(state().mutex);
    const auto* const mount = find(current(state()), path);
    return mount && mount->network ? mount->point : std::wstring();
}

void setAway(std::vector<std::wstring> roots)
{
    std::lock_guard lock(state().mutex);
    state().away = std::move(roots);
}
bool away(std::wstring_view path)
{
    if (!path.starts_with(L'/')) return false;
    std::lock_guard lock(state().mutex);
    return holds(state().away, path);
}
std::vector<std::wstring> awayRoots()
{
    std::lock_guard lock(state().mutex);
    return state().away;
}

QString server(std::wstring_view path)
{
    const auto mount = of(path);
    if (mount && !mount->share.empty()) return QString::fromStdWString(webdav::displayHost(unc::host(mount->share)));
    if (mount && mount->network) return QString::fromStdWString(mount->point);
    std::lock_guard lock(state().mutex);
    for (const auto& root : state().roots)
        if (posix::under(path, root)) return QString::fromStdWString(root);
    return QString::fromWCharArray(path.data(), qsizetype(path.size()));
}
}

// 上游用映射的盘符和资源管理器的记录，Linux 上对应挂载点和文件管理器的书签。
namespace ws::unc {
using namespace Qt::StringLiterals;

std::wstring fromMappedDrive(std::wstring_view) { return {}; }

std::wstring preferredOpenPath(std::wstring_view path)
{
    if (!isUnc(path)) return std::wstring(path);
    const auto wanted = canonical(path);
    std::wstring best;
    std::size_t deepest = 0;
    for (const auto& m : mounted::table()) {
        if (m.share.empty() || m.share.size() <= deepest || !contains(m.share, wanted)) continue;
        deepest = m.share.size();
        best = m.point + wanted.substr(m.share.size());
    }
    if (best.empty()) return std::wstring(path);
    std::ranges::replace(best, L'\\', L'/');
    return best;
}

std::vector<Known> knownShares()
{
    std::vector<Known> known;
    const auto add = [&](std::wstring path, std::wstring point) {
        path = canonical(path);
        if (path.empty() || std::ranges::any_of(known, [&](const Known& k) { return equal(k.path, path); })) return;
        known.push_back({std::move(path), std::move(point)});
    };
    for (const auto& m : mounted::table())
        if (!m.share.empty()) add(m.share, m.point);
    const auto addUrl = [&](const QString& url) {
        const auto text = url.toStdWString();
        auto path = net::fromSmbUrl(text);
        if (path.empty() && !url.startsWith(u"http")) path = webdav::uncFromUrl(text); // dav(s)、webdav(s)
        if (!path.empty()) add(std::move(path), {});
    };
    const auto open = [](QFile& file) { return file.size() < (1 << 20) && file.open(QIODevice::ReadOnly); };
    // GTK 和 Qt/KDE 文件对话框各自的书签，都是公开格式。
    if (QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/gtk-3.0/bookmarks"_s); open(file))
        for (const auto& line : QString::fromUtf8(file.readAll()).split(u'\n', Qt::SkipEmptyParts)) addUrl(line.section(u' ', 0, 0));
    if (QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/user-places.xbel"_s); open(file)) {
        QXmlStreamReader xml(&file);
        while (!xml.atEnd())
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == u"bookmark")
                addUrl(xml.attributes().value(u"href"_s).toString());
    }
    return known;
}
}
