#include <gio/gio.h> // 先于 Qt，避开 signals 宏
#include "FileTransfer.h"
#include "PosixPath.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSet>
#include <algorithm>
#include <memory>
#include <vector>
#include <climits>
#include <fts.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

namespace ws::filetransfer {
namespace {
struct Entry {
    QByteArray path;
    struct stat info;
};
struct Object {
    GFile* const file;
    explicit Object(const QByteArray& path) : file(g_file_new_for_path(path)) {}
    ~Object() { g_object_unref(file); }
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
};
QByteArray leaf(const QByteArray& path) { return path.mid(path.lastIndexOf('/') + 1); }
bool present(const QByteArray& path)
{
    struct stat st;
    return !::lstat(path, &st);
}
bool same(const struct stat& a, const struct stat& b) { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }
bool untouched(const Entry& entry)
{
    struct stat now;
    return !::lstat(entry.path, &now) && same(now, entry.info) && now.st_size == entry.info.st_size
        && now.st_mtim.tv_sec == entry.info.st_mtim.tv_sec && now.st_mtim.tv_nsec == entry.info.st_mtim.tv_nsec;
}
QByteArray linkTarget(const QByteArray& path)
{
    QByteArray target(PATH_MAX, Qt::Uninitialized);
    target.resize(std::max<ssize_t>(0, ::readlink(path, target.data(), size_t(target.size()))));
    return target;
}
Code meaning(int error)
{
    switch (error) {
    case EEXIST: case ENOTEMPTY: return Code::Exists;
    case EACCES: case EPERM: return Code::Denied;
    case EROFS: return Code::ReadOnly;
    case ENOSPC: case EDQUOT: return Code::NoSpace;
    case ENOENT: return Code::Missing;
    case EBUSY: return Code::Busy;
    default: return Code::Failed;
    }
}
Code meaning(const GError* error)
{
    if (error->domain != G_IO_ERROR) return Code::Failed;
    switch (error->code) {
    case G_IO_ERROR_CANCELLED: return Code::Cancelled;
    case G_IO_ERROR_EXISTS: return Code::Exists;
    case G_IO_ERROR_PERMISSION_DENIED: return Code::Denied;
    case G_IO_ERROR_READ_ONLY: return Code::ReadOnly;
    case G_IO_ERROR_NO_SPACE: return Code::NoSpace;
    case G_IO_ERROR_NOT_FOUND: return Code::Missing;
    case G_IO_ERROR_BUSY: return Code::Busy;
    default: return Code::Failed;
    }
}
// 改名，不覆盖已有的目标。返回 errno，成功为 0。
int relocate(const QByteArray& from, const QByteArray& to)
{
    if (!::renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE)) return 0;
    if (errno != EINVAL && errno != ENOSYS) return errno;
    // NFS 和部分 FUSE 不支持不覆盖改名，只能先查再改。
    if (present(to)) return EEXIST;
    return ::rename(from, to) ? errno : 0;
}
// 只用于本次操作自己创建的暂存目录。不跟随链接，不进入其他挂载。
void discard(const QByteArray& folder)
{
    char* const roots[] {const_cast<char*>(folder.constData()), nullptr};
    auto* tree = fts_open(roots, FTS_PHYSICAL | FTS_NOCHDIR | FTS_XDEV, nullptr);
    if (!tree) return;
    while (auto* item = fts_read(tree)) {
        if (item->fts_info == FTS_D) ::chmod(item->fts_path, 0700);
        else if (item->fts_info == FTS_DP) ::rmdir(item->fts_path);
        else ::unlink(item->fts_path);
    }
    fts_close(tree);
    if (present(folder)) qWarning("Incomplete transfer folder left behind");
}

class Job {
public:
    explicit Job(const Request& given) : ask(given), folder(given.folder)
    {
        while (folder.size() > 1 && folder.endsWith('/')) folder.chop(1);
        result.count = ask.sources.size();
    }
    Result run()
    {
        work();
        if (!staging.isEmpty()) discard(staging);
        return result;
    }

private:
    const Request& ask;
    QByteArray folder, staging;
    Result result;
    qint64 total = 0, copied = 0;
    QSet<QByteArray> taken;
    QElapsedTimer clock;
    qint64 reported = 0;

    bool fail(Code code, const QByteArray& path, int error = 0)
    {
        if (code != Code::Cancelled) qWarning("File transfer stopped (reason %d, detail %d)", int(code), error);
        result.code = code;
        result.name = leaf(path);
        return false;
    }
    bool cancelled() { return ask.cancel && g_cancellable_is_cancelled(ask.cancel) && !fail(Code::Cancelled, {}); }
    void report(qint64 bytes)
    {
        if (!ask.progress || clock.elapsed() - reported < 500) return;
        reported = clock.elapsed();
        ask.progress(total > 0 ? int(std::min<qint64>(99, bytes * 100 / total)) : 0);
    }
    static void step(goffset current, goffset, gpointer self) { static_cast<Job*>(self)->report(static_cast<Job*>(self)->copied + current); }

    // 动手之前先查清会失败的情况。
    bool check()
    {
        struct stat target;
        if (::stat(folder, &target)) return fail(meaning(errno), folder, errno);
        if (!S_ISDIR(target.st_mode)) return fail(Code::Missing, folder);
        if (ask.sources.isEmpty()) return fail(Code::Missing, {});
        QSet<QByteArray> names;
        for (const auto& source : ask.sources) {
            struct stat st;
            const auto name = leaf(source);
            if (!source.startsWith('/') || name.isEmpty() || name == "." || name == "..") return fail(Code::Failed, source);
            if (::lstat(source, &st)) return fail(meaning(errno), source, errno);
            if (S_ISDIR(st.st_mode)) {
                auto up = folder;
                for (struct stat parent = target, last {}; !same(parent, last);) {
                    if (same(parent, st)) return fail(Code::Inside, source);
                    last = parent;
                    up += "/..";
                    if (::stat(up, &parent)) break;
                }
            }
            if (names.contains(name) || present(folder + '/' + name)) return fail(Code::Exists, source);
            names.insert(name);
        }
        return true;
    }
    bool scan(const QByteArray& root, std::vector<Entry>& list)
    {
        char* const roots[] {const_cast<char*>(root.constData()), nullptr};
        const std::unique_ptr<FTS, decltype(&fts_close)> tree(fts_open(roots, FTS_PHYSICAL | FTS_NOCHDIR, nullptr), fts_close);
        if (!tree) return fail(meaning(errno), root, errno);
        for (;;) {
            errno = 0;
            auto* const item = fts_read(tree.get());
            if (!item) return errno ? fail(meaning(errno), root, errno) : true;
            if (cancelled()) return false;
            const QByteArray path(item->fts_path);
            switch (item->fts_info) {
            case FTS_DP: continue;
            case FTS_D: case FTS_F: case FTS_SL: case FTS_SLNONE: break;
            case FTS_DNR: case FTS_NS: case FTS_ERR: return fail(meaning(item->fts_errno), path, item->fts_errno);
            default: return fail(Code::Special, path);
            }
            if (!list.empty() && taken.contains(path)) { // 里层另外选中的那一项已经单独处理
                fts_set(tree.get(), item, FTS_SKIP);
                continue;
            }
            const Entry entry {path, *item->fts_statp};
            if (ask.move) {
                // 移动还要删源：里面的其他挂载不能跟着清空，删不掉的先说。
                if (!list.empty() && entry.info.st_dev != list.front().info.st_dev) return fail(Code::Mounted, root);
                const auto holder = list.empty() ? root.left(std::max<qsizetype>(1, root.lastIndexOf('/'))) : QByteArray();
                for (const auto& dir : {holder, S_ISDIR(entry.info.st_mode) ? path : QByteArray()})
                    if (!dir.isEmpty() && ::faccessat(AT_FDCWD, dir, W_OK | X_OK, AT_EACCESS)) return fail(meaning(errno), path, errno);
            }
            if (S_ISREG(entry.info.st_mode)) total += entry.info.st_size;
            list.push_back(entry);
        }
    }
    bool copy(const std::vector<Entry>& list, const QByteArray& target)
    {
        const auto root = list.front().path.size();
        for (const auto& entry : list) {
            if (cancelled()) return false;
            const auto to = target + entry.path.mid(root);
            if (S_ISDIR(entry.info.st_mode)) {
                if (::mkdir(to, 0700)) return fail(meaning(errno), entry.path, errno);
                continue;
            }
            const Object from(entry.path), dest(to);
            GError* error = nullptr;
            if (!g_file_copy(from.file, dest.file, G_FILE_COPY_NOFOLLOW_SYMLINKS, ask.cancel, step, this, &error)) {
                auto code = meaning(error);
                const int number = error->code;
                g_error_free(error);
                if (S_ISLNK(entry.info.st_mode) && (code == Code::Denied || code == Code::Failed)) code = Code::NoLinks;
                return fail(code, entry.path, number);
            }
            if (S_ISREG(entry.info.st_mode)) copied += entry.info.st_size;
            report(copied);
        }
        // 目录的权限和时间最后恢复，只读目录才放得进内容。最外层要等改名之后。
        for (auto entry = list.rbegin(); entry + 1 != list.rend(); ++entry)
            if (S_ISDIR(entry->info.st_mode)) attributes(entry->path, target + entry->path.mid(root));
        for (const auto& entry : list) {
            const auto to = target + entry.path.mid(root);
            struct stat now;
            if (::lstat(to, &now)) return fail(Code::Failed, entry.path, errno);
            if (S_ISDIR(entry.info.st_mode)) continue;
            const bool steady = untouched(entry);
            if (ask.move && !steady) return fail(Code::Changed, entry.path);
            const bool whole = S_ISLNK(entry.info.st_mode) ? linkTarget(to) == linkTarget(entry.path) : now.st_size == entry.info.st_size;
            if (steady && !whole) return fail(Code::Failed, entry.path);
        }
        return true;
    }
    static void attributes(const QByteArray& from, const QByteArray& to)
    {
        const Object source(from), dest(to);
        g_file_copy_attributes(source.file, dest.file, G_FILE_COPY_NOFOLLOW_SYMLINKS, nullptr, nullptr);
    }
    // 逐项核对后删除，不碰扫描之后新出现或改过的内容。
    bool removeSource(const std::vector<Entry>& list)
    {
        bool gone = true;
        for (auto entry = list.rbegin(); entry != list.rend(); ++entry) {
            if (S_ISDIR(entry->info.st_mode)) gone = !::rmdir(entry->path) && gone;
            else gone = untouched(*entry) && !::unlink(entry->path) && gone;
        }
        return gone || fail(Code::Kept, list.front().path, errno);
    }
    bool work()
    {
        clock.start();
        if (!check()) return false;
        auto sources = ask.sources;
        if (ask.move) {
            // 里层的先走，否则外层移走后就找不到它了。
            std::ranges::stable_sort(sources, std::ranges::greater(), &QByteArray::size);
            QByteArrayList other;
            for (const auto& source : std::as_const(sources)) {
                if (cancelled()) return false;
                const int error = relocate(source, folder + '/' + leaf(source));
                if (error == EXDEV) other << source;
                else if (error) return fail(meaning(error), source, error);
                else ++result.finished;
            }
            sources = other;
        }
        if (sources.isEmpty()) return true;
        std::vector<std::vector<Entry>> trees;
        qint64 needed = 0;
        struct stat target;
        if (::stat(folder, &target)) return fail(meaning(errno), folder, errno);
        for (const auto& source : std::as_const(sources)) {
            const auto before = total;
            if (!scan(source, trees.emplace_back())) return false;
            if (ask.move) taken.insert(source);
            // 同一文件系统内可能直接共享数据块，不预先判断。
            if (trees.back().front().info.st_dev != target.st_dev) needed += total - before;
        }
        struct statvfs space;
        if (needed > 0 && !::statvfs(folder, &space) && space.f_blocks > 0
            && needed > qint64(space.f_bavail) * qint64(space.f_frsize)) return fail(Code::NoSpace, folder, ENOSPC);

        // 先完整写进同一文件夹里的暂存目录，核对后再改名，半成品不会以正式名字出现。
        auto pattern = folder + "/.linuxshun-XXXXXX";
        if (!::mkdtemp(pattern.data())) return fail(meaning(errno), folder, errno);
        staging = pattern;
        for (const auto& list : trees) {
            const auto name = leaf(list.front().path);
            const auto draft = staging + '/' + name, final = folder + '/' + name;
            if (!copy(list, draft)) return false;
            if (ask.move) {
                // 写进磁盘之后才删源。
                const posix::Fd disk(::open(staging, O_RDONLY | O_DIRECTORY | O_CLOEXEC));
                if (disk.fd < 0 || ::syncfs(disk.fd)) return fail(meaning(errno), final, errno);
            }
            if (cancelled()) return false;
            if (const int error = relocate(draft, final)) return fail(meaning(error), final, error);
            if (S_ISDIR(list.front().info.st_mode)) attributes(list.front().path, final);
            if (ask.move && !removeSource(list)) return false;
            ++result.finished;
        }
        return true;
    }
};
}

Result run(const Request& request) { return Job(request).run(); }

QString Result::text() const
{
    const auto tr = [](const char* words) { return QCoreApplication::translate("ws::FileTransfer", words); };
    QString why;
    switch (code) {
    case Code::Done: return {};
    case Code::Cancelled: why = tr("操作已取消。"); break;
    case Code::Missing: why = tr("找不到“%1”，它可能已被移走或磁盘已断开。"); break;
    case Code::Exists: why = tr("目标文件夹里已有“%1”，没有覆盖。"); break;
    case Code::Inside: why = tr("不能把文件夹“%1”放进它自己里面。"); break;
    case Code::Denied: why = tr("没有权限处理“%1”，请检查它和目标文件夹的权限。"); break;
    case Code::ReadOnly: why = tr("磁盘是只读的，无法写入。"); break;
    case Code::NoSpace: why = tr("目标磁盘空间不足。"); break;
    case Code::NoLinks: why = tr("目标磁盘不支持符号链接“%1”。"); break;
    case Code::Special: why = tr("“%1”是管道、设备等特殊文件，无法复制。"); break;
    case Code::Mounted: why = tr("“%1”里挂载着其他磁盘，请先卸载，或改用复制。"); break;
    case Code::Busy: why = tr("“%1”正在使用，无法移动。"); break;
    case Code::Changed: why = tr("“%1”在移动过程中有改动，原文件已保留。"); break;
    case Code::Kept: why = tr("“%1”已完整复制到目标，但原文件没能全部删除。"); break;
    case Code::Failed: why = tr("处理“%1”时出错，请检查磁盘是否仍然连接。"); break;
    }
    why.replace(QStringLiteral("%1"), posix::text(std::string_view(name.constData(), size_t(name.size()))));
    if (finished > 0) why += u' ' + tr("前 %1 项已经完成。").arg(finished);
    return why;
}
}
