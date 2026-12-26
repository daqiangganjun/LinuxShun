#include "Scan.h"
#include "Unsupported.h"
#include "../network/Mounted.h"
#include "../network/RemoteFs.h"
#include <QStorageInfo>
#include <QDir>
#include <dirent.h>
#include <deque>
#include <filesystem>
#include <sys/stat.h>
#include <set>

namespace ws::posix {
std::string raw(std::wstring_view name) { return native(name).toStdString(); }

std::wstring canonical(std::wstring_view path, bool followLast)
{
    if (forbidden(path)) return {};
    auto part = path;
    if (!followLast && path != L"/")
        part = path.substr(0, std::max<std::size_t>(1, path.rfind(L'/')));
    const auto bytes = native(part);
    std::unique_ptr<char, decltype(&free)> resolved(::realpath(bytes.constData(), nullptr), free);
    if (!resolved) return {};
    auto result = text(resolved.get()).toStdWString();
    return followLast || path == L"/" ? result : join(result, leaf(path));
}

Mounts::Mounts(QByteArray input)
{
    if (input.isEmpty()) {
        QFile file(QStringLiteral("/proc/self/mountinfo"));
        if (file.open(QIODevice::ReadOnly)) input = file.readAll();
    }
    std::set<QByteArray> seen;
    for (auto row : input.split('\n')) {
        auto columns = row.split(' ');
        const auto sep = columns.indexOf("-");
        if (sep < 6 || columns.size() <= sep + 2) continue;
        auto path = columns.at(4);
        path.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\");
        const auto fs = columns.at(sep + 1);
        const bool special = (fs.startsWith("fuse") && fs != "fuseblk") || fs.startsWith("nfs") || fs == "cifs" || fs == "smb3"
            || fs == "9p" || fs == "ceph" || fs == "autofs" || fs == "afs" || fs == "proc" || fs == "sysfs"
            || fs == "devtmpfs" || fs == "devpts" || fs.startsWith("cgroup") || fs == "debugfs" || fs == "tracefs"
            || fs == "tmpfs" || fs == "bpf" || fs == "hugetlbfs" || fs == "nsfs"
            || fs == "securityfs" || fs == "configfs" || fs == "rpc_pipefs" || fs == "mqueue" || fs == "ramfs";
        const bool bind = (columns.at(3) != "/" && fs != "btrfs") || !seen.insert(columns.at(2)+'/'+columns.at(3)).second;
        mounts.push_back({text(std::string_view(path)).toStdWString(), fs.toStdString(), special || bind});
    }
    std::ranges::sort(mounts, std::greater{}, [](const auto& e) { return e.path.size(); });
}

bool Mounts::blocked(std::wstring_view path, std::wstring_view root) const
{
    if (forbidden(path)) return true;
    for (const auto& mount : mounts) {
        if (mount.path.size() > path.size() || !under(path, mount.path)) continue;
        return mount.skip && !under(root, mount.path);
    }
    return false;
}

void Tree::select(const std::vector<std::wstring>& paths)
{
    mounts.store(std::make_shared<Mounts>());
    std::unique_lock lock(mutex);
    std::erase_if(roots, [&](const auto& p) { return std::ranges::find(paths, p.first) == paths.end(); });
    for (auto& path : paths) roots.try_emplace(path, path);
    std::erase_if(links, [&](const auto& p) {
        return std::ranges::none_of(paths, [&](const auto& path) { return under(p.first, path); });
    });
}

// 保留下每一跳及尚不存在的目标，便于监听链接替换和目标恢复。
std::vector<std::wstring> rootRoute(const std::wstring& path)
{
    namespace fs = std::filesystem;
    if (forbidden(path)) return {path};
    const fs::path start(raw(path));
    std::deque<fs::path> todo(start.begin(), start.end());
    fs::path current;
    std::vector<std::wstring> route;
    while (!todo.empty()) {
        auto part = std::move(todo.front());
        todo.pop_front();
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            current = current.parent_path();
            continue;
        }
        current /= part;
        if (current == "/") continue;
        const auto name = text(current.native()).toStdWString();
        if (forbidden(name)) break;
        std::error_code error;
        const auto target = fs::read_symlink(current, error);
        if (error == std::errc::invalid_argument) continue;
        if (error) {
            for (const auto& rest : todo) current /= rest;
            break;
        }
        if (route.size() == 40) break;
        route.push_back(name);
        current = current.parent_path();
        todo.insert(todo.begin(), target.begin(), target.end());
    }
    route.push_back(text(current.native()).toStdWString());
    return route;
}

bool Tree::bindRoot(const std::wstring& path, std::stop_token stop)
{
    const auto route = bounded([path] { return rootRoute(path); }, [stop] { return stop.stop_requested(); }, std::chrono::seconds(4), ioLane(path));
    const auto& physical = route ? route->back() : path;
    std::unique_lock lock(mutex);
    if (roots[path] == physical) return false;
    forget(path);
    roots[path] = physical;
    return true;
}

std::wstring Tree::real(std::wstring_view path, bool includeLast) const
{
    std::shared_lock lock(mutex);
    const std::wstring* target = nullptr;
    std::size_t prefix = 0;
    for (const auto* table : {&roots, &links}) {
        for (const auto& [alias, real] : *table) {
            if (alias.size() > prefix && under(path, alias) && (includeLast || table == &roots || path != alias)) {
                prefix = alias.size();
                target = &real;
            }
        }
    }
    if (!target) return std::wstring(path);
    if (*target == L"/" && path.size() > prefix && path[prefix] == L'/') return std::wstring(path.substr(prefix));
    return *target + std::wstring(path.substr(prefix));
}

bool Tree::allowed(std::wstring_view path, std::wstring_view disk) const
{
    std::shared_lock lock(mutex);
    std::wstring_view selected;
    std::size_t longest = 0;
    for (auto& [alias, base] : roots)
        if (alias.size() > longest && under(path, alias)) {
            longest = alias.size();
            selected = base;
        }
    return !mounts.load()->blocked(disk, under(disk, selected) ? selected : std::wstring_view{});
}

std::wstring Tree::target(std::wstring_view path) const
{
    const auto disk = real(path, false);
    return directoryLinkTarget(disk);
}

bool Tree::acceptLink(const std::wstring& alias, const std::wstring& target)
{
    if (target.empty() || target == L"/" || mounts.load()->blocked(target)) return false;
    const auto location = real(alias, false);
    if (under(location, target)) return false;
    std::unique_lock lock(mutex);
    for (const auto& [name, root] : roots)
        if (under(root, target) || under(target, root)) return false;
    for (const auto& [name, parent] : links)
        if (name != alias && under(alias, name) && (under(parent, target) || under(target, parent))) return false;
    return true;
}

namespace {
FileTime seconds(const statx_timestamp& time)
{
    return FileTime(std::clamp<std::int64_t>(time.tv_sec, 0, UINT32_MAX));
}

PathProbe metadata(int dir, const char* name)
{
    PathProbe p;
    struct statx st {};
    if (statx(dir, name, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | AT_STATX_DONT_SYNC,
        STATX_TYPE | STATX_MTIME | STATX_BTIME | STATX_SIZE, &st))
        return p;
    bool folder = S_ISDIR(st.stx_mode);
    if (!folder && !S_ISLNK(st.stx_mode) && !S_ISREG(st.stx_mode)) {
        errno = ENOENT;
        return p;
    }
    p.attributes = 0;
    if (S_ISLNK(st.stx_mode)) {
        struct statx target {};
        folder = !statx(dir, name, AT_NO_AUTOMOUNT | AT_STATX_DONT_SYNC, STATX_TYPE, &target) && S_ISDIR(target.stx_mode);
        p.attributes |= FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE;
        p.reparseTag = 0xA000000C;
    }
    if (folder) p.attributes |= FILE_ATTRIBUTE_DIRECTORY;
    if (name[0] == '.') p.attributes |= FILE_ATTRIBUTE_HIDDEN;
    p.modified = seconds(st.stx_mtime);
    p.created = seconds(st.stx_btime);
    p.size = folder ? kUnknownSize : packSize(st.stx_size);
    return p;
}

struct Listing {
    DirListing out;
    int error = 0;
    std::size_t seen = 0; // 目录里实际有几个条目，包括被规则排除的
};

Listing enumerate(const Crawler& crawler, const Crawler::Root& root, const std::wstring& disk, std::stop_token stop)
{
    Listing result;
    auto& out = result.out;
    auto fd = openPath(native(disk), O_DIRECTORY | O_RDONLY);
    if (fd < 0) return {{}, errno};
    auto closeDir = [](DIR* dir) { ::closedir(dir); };
    std::unique_ptr<DIR, decltype(closeDir)> dir(fdopendir(fd));
    if (!dir) { ::close(fd); return {{}, errno}; }
    auto tree = crawler.tree;
    if (tree && !mounted::network(disk)) // 网络挂载收不到远端的改动，靠定时核对
        if (auto watcher = tree->watcher.load().lock()) watcher->track(fd, root.path);
    while (!stop.stop_requested()) {
        errno = 0;
        const auto* ent = readdir(dir.get());
        if (!ent) { result.error = errno; break; }
        std::string_view rawName(ent->d_name);
        if (rawName == "." || rawName == "..") continue;
        ++result.seen;
        if (tree && (ent->d_type == DT_DIR || ent->d_type == DT_UNKNOWN)) {
            const auto name = text(rawName).toStdWString();
            const auto child = join(root.path, name);
            if (!tree->allowed(child, join(disk, name))) {
                if (auto watcher = tree->watcher.load().lock()) watcher->skip(child);
                continue;
            }
        }
        auto p = metadata(fd, ent->d_name);
        if (p.attributes == INVALID_FILE_ATTRIBUTES) {
            if (errno != ENOENT) out.unreadable.emplace_back(rawName);
            continue;
        }
        bool folder = p.attributes & FILE_ATTRIBUTE_DIRECTORY;
        auto wide = folder ? text(rawName).toStdWString() : std::wstring{};
        if (folder && tree) {
            std::shared_lock lock(tree->mutex);
            if (tree->roots.size() > 1 && tree->roots.contains(join(root.path, wide))) continue;
        }
        if (folder && disk != root.path && crawler.isExcludedDir(join(disk, wide), wide)) continue;
        const auto before = out.items.size();
        crawler.addToListing(out, root, rawName, wide, Crawler::attributeFlags(p.attributes),
            Crawler::shouldDescend(p.attributes, p.reparseTag), 0, p.modified, p.size, p.created);
        if (out.items.size() > before && Crawler::isDirectoryLink(p.attributes, p.reparseTag))
            out.links.push_back(out.scratchPath);
    }
    if (stop.stop_requested()) result.error = ECANCELED;
    return result;
}
}

namespace {
PathProbe probeOf(const net::Item& item)
{
    const bool folder = item.attributes & FILE_ATTRIBUTE_DIRECTORY;
    PathProbe p;
    p.attributes = item.attributes;
    p.modified = item.written ? fileTimeOf(item.written) : 0;
    p.created = item.created ? fileTimeOf(item.created) : 0;
    p.size = folder ? kUnknownSize : packSize(item.size);
    return p;
}
bool remote(std::wstring_view path) { return path.starts_with(L"\\\\"); }
}

bool list(const Crawler& crawler, const Crawler::Root& root, DirListing& out, std::stop_token stop)
{
    out.clear();
    if (remote(root.path)) { // 用户输入的服务器文件夹
        std::vector<net::Item> items;
        if (net::list(root.path, items, [&] { return stop.stop_requested(); })) return false;
        for (const auto& item : items) {
            const auto p = probeOf(item);
            crawler.addToListing(out, root, {}, item.name, Crawler::attributeFlags(p.attributes),
                (p.attributes & FILE_ATTRIBUTE_DIRECTORY) && !(p.attributes & FILE_ATTRIBUTE_REPARSE_POINT), 0, p.modified, p.size, p.created);
        }
        return true;
    }
    if (crawler.isExcludedPath(root.path)) return false;
    const auto tree = crawler.tree;
    const auto disk = tree ? tree->real(root.path) : root.path;
    if (disk != root.path && crawler.isExcludedPath(disk)) return false;
    if (tree && !tree->allowed(root.path, disk)) return false;
    auto result = bounded([crawler, root, disk, stop] { return enumerate(crawler, root, disk, stop); },
        [stop] { return stop.stop_requested(); }, std::chrono::seconds(30), ioLane(disk));
    if (!result || result->error) {
        if (tree && !stop.stop_requested() && !mounted::network(disk))
            if (auto watcher = tree->watcher.load().lock()) watcher->failed(root.path, result ? result->error : ETIMEDOUT);
        return false;
    }
    if (tree && !result->seen && tree->emptiedMount(root.path)) return false;
    out = std::move(result->out);
    if (tree && !out.unreadable.empty() && !mounted::network(disk))
        if (auto watcher = tree->watcher.load().lock()) watcher->failed(root.path, EACCES);
    return true;
}

bool Tree::emptiedMount(const std::wstring& path) const
{
    std::function<void()> tell;
    {
        std::shared_lock lock(mutex);
        if (!filledMounts.contains(path)) return false;
        tell = mountEmptied;
    }
    if (tell) tell();
    return true;
}

PathProbe probe(const Crawler& crawler, const std::wstring& path)
{
    if (remote(path)) return probePath(path);
    auto tree = crawler.tree;
    const auto disk = tree ? tree->real(path, false) : path;
    if (disk != path && crawler.isExcludedPath(disk)) return {};
    if (tree && !tree->allowed(path, disk)) {
        if (auto watcher = tree->watcher.load().lock()) watcher->skip(path);
        return {};
    }
    return probePath(disk);
}
}

namespace ws {
PathProbe probePath(const std::wstring& path)
{
    if (net::Item item; posix::remote(path)) return net::stat(path, item) ? PathProbe {} : posix::probeOf(item);
    return posix::bounded([path]() -> PathProbe {
        const auto slash = path.rfind(L'/');
        if (slash == path.npos) return {};
        posix::Fd parent(posix::openPath(posix::native(path.substr(0, std::max<std::size_t>(1, slash))), O_DIRECTORY | O_PATH));
        if (parent.fd < 0) return {};
        return posix::metadata(parent.fd, posix::native(posix::leaf(path)).constData());
    }, {}, std::chrono::seconds(4), posix::ioLane(path)).value_or(PathProbe{});
}

std::wstring directoryLinkTarget(std::wstring_view path)
{
    return posix::bounded([path = std::wstring(path)]() -> std::wstring {
        struct stat st {};
        if (lstat(posix::native(path), &st) || !S_ISLNK(st.st_mode)) return {};
        auto target = posix::canonical(path, true);
        if (target.empty() || stat(posix::native(target), &st) || !S_ISDIR(st.st_mode)) return {};
        return target;
    }, {}, std::chrono::seconds(4), posix::ioLane(path)).value_or(std::wstring{});
}

bool hasDirectoryLink(std::wstring_view path, std::wstring_view)
{
    posix::Fd fd(posix::openPath(posix::native(path), O_PATH));
    return fd.fd < 0 && errno != ENOENT;
}

bool isExternalVolume(std::wstring_view root)
{
    return posix::under(root, L"/media") || posix::under(root, L"/run/media");
}
bool isSystemDiskVolume(std::wstring_view path)
{
    struct stat a {}, b {};
    return !stat("/", &a) && !stat(posix::native(path), &b) && a.st_dev == b.st_dev;
}
bool isPortableOperatingSystem() { unsupported("Windows To Go"); return false; }
bool volumeSelected(std::wstring_view root, const std::optional<std::vector<std::wstring>>& selected)
{
    return !selected || std::ranges::find(*selected, root) != selected->end();
}
std::vector<VolumeInfo> listLocalVolumes(bool, const std::vector<std::wstring>& untouched,
    const std::optional<std::vector<std::wstring>>& selected, std::vector<UnreadyVolume>*)
{
    std::vector<VolumeInfo> out;
    for (const auto& path : selected.value_or(std::vector{QDir::homePath().toStdWString()}))
        if (std::ranges::find(untouched, path) == untouched.end()) out.push_back({path});
    return out;
}
bool volumeReadyNow(std::wstring_view path)
{
    if (net::Item item; posix::remote(path)) return net::stat(path, item) == 0;
    return posix::bounded([path = std::wstring(path)]() -> bool {
        posix::Fd fd(posix::openPath(posix::native(path), O_DIRECTORY | O_PATH));
        return fd.fd >= 0;
    }, {}, std::chrono::seconds(4), posix::ioLane(path)).value_or(bool{});
}
bool driveLetterExists(std::wstring_view root) { return root.starts_with(L'/'); }
VolumePlacement placementOf(std::wstring_view root)
{
    return {std::uint32_t(qHash(posix::native(root))), false};
}
}

void ws::posix::Tree::watchExisting(const FileIndex& index, std::stop_token stop)
{
    const auto watching = watcher.load().lock();
    if (!watching) return;
    std::vector<std::wstring> paths;
    {
        auto lock = index.longReadLock();
        for (EntryId id = 0; id < index.slotCount(); ++id) {
            const auto& e = index.scan(id);
            if (!e.isDeleted() && e.isDir() && !(e.flags & EntryFlag::Offline)) paths.push_back(index.wpath(id));
        }
    }
    for (auto& path : paths) {
        if (stop.stop_requested()) return;
        const auto disk = real(path);
        if (!allowed(path, disk) || mounted::network(disk)) continue;
        auto fd = bounded([disk] { return std::make_shared<Fd>(openPath(native(disk), O_RDONLY | O_DIRECTORY)); },
            [stop] { return stop.stop_requested(); });
        if (fd && (*fd)->fd >= 0) watching->track((*fd)->fd, path);
        else watching->failed(path, EIO);
    }
}

void ws::posix::Tree::forget(const std::wstring& path)
{
    links.erase(path);
    const auto prefix = path + L'/';
    auto it = links.lower_bound(prefix);
    while (it != links.end() && it->first.starts_with(prefix)) it = links.erase(it);
}
