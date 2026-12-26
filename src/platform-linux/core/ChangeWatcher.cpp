#include "ChangeWatcher.h"
#include "HeapTrim.h"
#include "IndexService.h"
#include "Scan.h"
#include "WatchPaths.h"
#include "../network/Mounted.h"
#include "../network/RemoteFs.h"
#include <map>
#include <poll.h>
#include <set>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unordered_set>

namespace ws {
using namespace std::chrono_literals;
namespace {
using Clock = std::chrono::steady_clock;
using Kind = FsChange::Kind;
constexpr auto mask = IN_ONLYDIR | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF
    | IN_MOVE_SELF | IN_MODIFY | IN_CLOSE_WRITE | IN_ATTRIB;
struct Root {
    posix::Fd queue {inotify_init1(IN_NONBLOCK | IN_CLOEXEC)};
    std::wstring path;
    posix::WatchPaths watches;
    std::map<int, std::set<std::wstring>> parents;
    std::map<int, unsigned> retired;
    bool incomplete = false;
    int parentError = 0;
    std::uint64_t overflows = 0;
    explicit Root(std::wstring name) : path(std::move(name)) {}

    void forget(const std::wstring& dir)
    {
        watches.erase(dir, [this](int wd) {
            if (!parents.contains(wd) && !inotify_rm_watch(queue.fd, wd))
                ++retired[wd];
        });
    }

    void drain(std::vector<FsChange>& batch, bool writes)
    {
        std::map<unsigned, std::size_t> moved;
        int cached = -1; // 事件成串落在同一目录：路径只拼一次
        std::vector<std::wstring> names;
        alignas(inotify_event) char bytes[65536];
        for (int j = 0; j < 8; ++j) {
            const auto size = ::read(queue.fd, bytes, sizeof bytes);
            if (size <= 0) break;
            for (int i = 0; i < size;) {
                const auto& e = *reinterpret_cast<const inotify_event*>(bytes + i);
                i += sizeof e + e.len;
                if (e.mask & IN_Q_OVERFLOW) {
                    incomplete = true;
                    ++overflows;
                    batch.push_back({Kind::Overflow, path});
                    continue;
                }
                if (auto it = retired.find(e.wd); it != retired.end()) {
                    if ((e.mask & IN_IGNORED) && --it->second == 0) retired.erase(it);
                    continue;
                }
                if (auto parent = parents.find(e.wd); parent != parents.end()) {
                    if ((e.mask & (IN_MOVE_SELF | IN_DELETE_SELF | IN_UNMOUNT)) ||
                        (e.len && (e.mask & (IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE | IN_CREATE))
                            && parent->second.contains(posix::text(e.name).toStdWString()))) {
                        forget(path);
                        cached = -1;
                        batch.push_back({Kind::Removed, path});
                        batch.push_back({Kind::Added, path});
                    }
                    if (e.mask & IN_IGNORED) parents.erase(parent);
                }
                if (!watches.has(e.wd)) continue;
                if (e.mask & IN_IGNORED) {
                    watches.drop(e.wd);
                    cached = -1;
                    continue;
                }
                if (cached != e.wd) {
                    names = watches.paths(e.wd);
                    cached = e.wd;
                }
                for (const auto& dir : names) {
                    if (e.mask & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT)) {
                        if (path == dir) batch.push_back({Kind::Removed, path});
                        continue;
                    }
                    if (!e.len) continue;
                    const auto full = posix::join(dir, posix::text(e.name).toStdWString());
                    if (names.size() == 1 && !(e.mask & IN_ISDIR) && e.cookie) {
                        if (e.mask & IN_MOVED_FROM)
                            moved[e.cookie] = batch.size();
                        if (auto from = moved.find(e.cookie); (e.mask & IN_MOVED_TO) && from != moved.end()
                            && from->second + 1 == batch.size()) {
                            batch.back().kind = Kind::RenamedFrom;
                            batch.push_back({Kind::RenamedTo, full});
                            continue;
                        }
                    }
                    // 目录和跨队列移动需要重新注册监听，且不能复用被替换目录的旧正文。
                    if (e.mask & (IN_MOVED_FROM | IN_DELETE)) {
                        if (e.mask & IN_ISDIR) {
                            forget(full);
                            cached = -1;
                        }
                        batch.push_back({Kind::Removed, full});
                    } else if (e.mask & (IN_MOVED_TO | IN_CREATE)) {
                        if (e.mask & IN_MOVED_TO) batch.push_back({Kind::Removed, full});
                        batch.push_back({Kind::Added, full});
                    } else if (writes && !(e.mask & IN_ISDIR)) {
                        batch.push_back({Kind::Modified, full});
                    }
                }
            }
        }
    }
};
}

namespace {
// 同一批里后来又删掉的，先前的新增、改动和删除都不用做了：编译器的临时文件一出现就消失，
// 逐个去查一遍只会让监视线程跟不上、队列溢出而整棵重扫。改名成对出现，不跨过它合并。
void coalesce(std::vector<FsChange>& batch)
{
    std::unordered_set<std::wstring_view> removed, modified;
    std::vector<bool> drop(batch.size());
    for (std::size_t i = batch.size(); i-- > 0;) {
        const auto& c = batch[i];
        if (c.kind == Kind::Added) drop[i] = removed.contains(c.path);
        else if (c.kind == Kind::Removed) drop[i] = !removed.insert(c.path).second;
        else if (c.kind == Kind::Modified) drop[i] = removed.contains(c.path) || !modified.insert(c.path).second;
        else {
            removed.clear();
            modified.clear();
        }
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < batch.size(); ++i)
        if (!drop[i]) {
            if (kept != i) batch[kept] = std::move(batch[i]); // 视图指向的字符串此后不再用
            ++kept;
        }
    batch.erase(batch.begin() + kept, batch.end());
}
}

// 网络共享没有 inotify，由服务器推送变化。每个共享一个线程。
struct Follow {
    enum class State { Starting, Watching, Ended };
    std::mutex mutex;
    std::condition_variable cv;
    State state = State::Starting;
    std::jthread thread; // 最后声明：先于其余成员结束
    void set(State next)
    {
        std::lock_guard lock(mutex);
        state = next;
        cv.notify_all();
    }
    bool ended()
    {
        std::lock_guard lock(mutex);
        return state == State::Ended;
    }
};

struct ChangeWatcher::Platform {
    std::map<std::wstring, std::shared_ptr<Follow>> follows;
    posix::Fd event {eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)};
    std::map<std::wstring, std::shared_ptr<Root>> roots;
    struct Gap {
        LostEventsBackoff backoff;
        Clock::time_point due {};
        int error = 0;
    };
    std::map<std::wstring, Gap> gaps;
    std::set<std::wstring> pending;
    std::set<std::wstring> skipped;
    int limit = -1;
    bool managed = false;

    void wake() const
    {
        if (event.fd >= 0 && eventfd_write(event.fd, 1) && errno != EAGAIN)
            qWarning("Watcher wake failed (errno %d)", errno);
    }
    void fail(const std::wstring& path, int error)
    {
        auto& gap = gaps[path];
        const auto now = Clock::now();
        pending.insert(path);
        gap.error = error;
        if (gap.due == Clock::time_point::max() || gap.due <= now) {
            gap.due = now + gap.backoff.next(now);
            wake();
        }
    }
    std::shared_ptr<Root> owner(const std::wstring& path) const
    {
        std::shared_ptr<Root> best;
        for (const auto& [key, root] : roots)
            if (posix::under(path, key) && (!best || key.size() > best->path.size())) best = root;
        return best;
    }
};

ChangeWatcher::ChangeWatcher(Handler handler, Tell tell)
    : m_handler(std::move(handler)), m_tell(tell), m_platform(std::make_unique<Platform>())
{
    // 大块用完即还给系统，不让 glibc 把门槛抬到几十兆、把扫描和事件批次留在分配区里。
    mallopt(M_MMAP_THRESHOLD, 1 << 20);
    bool ok;
    const auto limit = qEnvironmentVariableIntValue("LINUXSHUN_WATCH_LIMIT", &ok);
    if (ok) m_platform->limit = limit;
    m_thread = std::jthread([this](std::stop_token stop) { run(stop); });
}
ChangeWatcher::~ChangeWatcher() { shutdown(); }
void ChangeWatcher::shutdown()
{
    m_thread.request_stop();
    m_platform->wake();
    if (m_thread.joinable()) m_thread.join();
    decltype(m_platform->follows) follows;
    {
        std::lock_guard guard(m_mutex);
        follows.swap(m_platform->follows);
    }
    for (const auto& [path, follow] : follows) follow->thread.request_stop();
}
void ChangeWatcher::setTell(Tell tell) { std::lock_guard guard(m_mutex); m_tell = tell; }
std::vector<std::wstring> ChangeWatcher::roots() const
{
    std::lock_guard guard(m_mutex);
    return m_watching;
}

namespace {
void enroll(ChangeWatcher& watcher, const std::wstring& path)
{
    auto dir = posix::bounded([path] {
        return std::make_shared<posix::Fd>(posix::openPath(posix::native(path), O_DIRECTORY | O_RDONLY));
    });
    if (!dir || (*dir)->fd < 0) return;
    watcher.track((*dir)->fd, path);
    DirListing list;
    if (!Crawler({}).listDirectory({kNoEntry,path}, list)) return;
    for (auto& child : list.items)
        if (child.descend) enroll(watcher, posix::join(path, list.wideName(child)));
}
}

void ChangeWatcher::followShares(const std::vector<std::wstring>& roots)
{
    std::vector<std::shared_ptr<Follow>> dropped, made;
    ChangeWatcher::Tell tell;
    {
        std::lock_guard guard(m_mutex);
        tell = m_tell;
        std::erase_if(m_platform->follows, [&](const auto& pair) {
            const bool gone = std::ranges::find(roots, pair.first) == roots.end() || pair.second->ended();
            if (gone) dropped.push_back(pair.second);
            return gone;
        });
        for (const auto& path : roots) {
            if (m_platform->follows.contains(path)) continue;
            auto follow = std::make_shared<Follow>();
            m_platform->follows[path] = follow;
            made.push_back(std::move(follow));
        }
    }
    dropped.clear(); // 停下并等它们结束。处理函数会取锁，因此在锁外
    for (const auto& follow : made) {
        std::wstring path;
        {
            std::lock_guard guard(m_mutex);
            for (const auto& [key, value] : m_platform->follows) if (value == follow) path = key;
        }
        follow->thread = std::jthread([this, path, tell, f = follow.get()](std::stop_token stop) {
            bool told = false;
            const auto transport = net::transport(net::Kind::Smb);
            const auto error = !transport ? ERROR_NOT_SUPPORTED : transport->follow(path, tell, stop,
                [&] { told = true; f->set(Follow::State::Watching); },
                [&](std::vector<FsChange>&& changes) { m_handler(std::move(changes)); });
            f->set(Follow::State::Ended);
            if (stop.stop_requested()) return;
            {
                std::lock_guard guard(m_mutex);
                std::erase(m_watching, path);
            }
            // 从未接受过监听的服务器按定时核对处理。中途断开则可能漏掉了变化。
            if (told) {
                qInfo("Share notifications ended (error %lu)", static_cast<unsigned long>(error));
                m_handler({{Kind::Overflow, path}});
            }
        });
    }
    const auto until = Clock::now() + 10s;
    for (const auto& follow : made) {
        std::unique_lock lock(follow->mutex);
        follow->cv.wait_until(lock, until, [&] { return follow->state != Follow::State::Starting; });
        if (follow->state == Follow::State::Starting) follow->thread.request_stop();
    }
}

void ChangeWatcher::setRoots(std::vector<std::wstring> roots, std::vector<Fallback> instead)
{
    const auto wanted = roots;
    const auto shares = std::ranges::stable_partition(roots, [](const auto& root) { return !root.starts_with(L"\\\\"); });
    const std::vector<std::wstring> remote(shares.begin(), shares.end());
    roots.erase(shares.begin(), shares.end());
    followShares(remote);
    std::unique_lock guard(m_mutex);
    m_instead = std::move(instead);
    auto& p = *m_platform;
    std::erase_if(p.roots, [&](const auto& pair) { return std::ranges::find(roots, pair.first) == roots.end(); });
    for (const auto& name : roots) {
        if (!p.roots.contains(name)) p.roots[name] = std::make_shared<Root>(name);
    }
    std::erase_if(p.gaps, [&](const auto& pair) { return !p.owner(pair.first); });
    std::erase_if(p.skipped, [&](const auto& path) { return !p.owner(path); });
    m_watching.clear();
    for (const auto& root : wanted)
        if (!root.starts_with(L"\\\\") || (p.follows.contains(root) && !p.follows[root]->ended())) m_watching.push_back(root);
    p.wake();
    const bool managed = p.managed;
    guard.unlock();
    if (!managed) {
        for (const auto& name : roots) {
            if (mounted::network(name)) continue;
            ancestors(name, name);
            enroll(*this, name);
        }
    }
}

void ChangeWatcher::track(int fd, const std::wstring& path)
{
    std::lock_guard lock(m_mutex);
    auto root = m_platform->owner(path);
    if (!root) return;
    const auto limit = m_platform->limit;
    if (limit >= 0 && root->watches.size() >= std::size_t(limit) && root->watches.find(path) < 0) {
        m_platform->fail(path, ENOSPC);
        return;
    }
    const auto handle = "/proc/self/fd/" + QByteArray::number(fd);
    const int wd = inotify_add_watch(root->queue.fd, handle, mask);
    if (wd < 0) {
        m_platform->fail(path, errno);
        return;
    }
    if (const int had = root->watches.find(path); had >= 0 && had != wd) root->forget(path);
    root->watches.add(path, wd);
    if (path != root->path || !root->parentError) m_platform->gaps.erase(path);
    if (root->path == path) root->incomplete = false;
}

void ChangeWatcher::ancestors(const std::wstring& root, const std::wstring& path)
{
    std::shared_ptr<Root> target;
    {
        std::lock_guard guard(m_mutex);
        target = m_platform->owner(root);
        if (!target) return;
        if (target->queue.fd < 0) {
            target->queue.fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
            if (target->queue.fd < 0) {
                m_platform->fail(root, errno);
                return;
            }
            m_platform->wake();
        }
    }
    auto result = posix::bounded([root, path, target] {
        std::map<int, std::set<std::wstring>> list;
        const auto route = posix::rootRoute(root);
        int error = route.back() == path ? 0 : EAGAIN;
        for (const auto& step : route) {
            if (posix::forbidden(step)) continue;
            for (auto dir = std::wstring_view(step); dir.size() > 1;) {
                auto child = posix::leaf(dir);
                dir = dir.substr(0, std::max<std::size_t>(1, dir.rfind(L'/')));
                posix::Fd fd(posix::openPath(posix::native(dir), O_DIRECTORY | O_PATH));
                if (fd.fd < 0 && errno == ENOENT) continue;
                if (fd.fd < 0) { error = errno; continue; }
                const auto alias = "/proc/self/fd/" + QByteArray::number(fd.fd);
                auto wd = inotify_add_watch(target->queue.fd, alias, IN_ONLYDIR | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO
                    | IN_MOVE_SELF | IN_DELETE_SELF | IN_MASK_ADD);
                if (wd < 0) { error = errno; continue; }
                list[wd].emplace(child);
            }
        }
        if (route != posix::rootRoute(root)) error = EAGAIN;
        return std::pair(std::move(list), error);
    });
    std::lock_guard guard(m_mutex);
    if (target != m_platform->owner(root)) return;
    target->parentError = result ? result->second : ETIMEDOUT;
    if (target->parentError) m_platform->fail(root, target->parentError);
    if (!result) return;
    for (const auto& [wd, child] : target->parents)
        if (!result->first.contains(wd) && !target->watches.has(wd) && !inotify_rm_watch(target->queue.fd, wd))
            ++target->retired[wd];
    target->parents = std::move(result->first);
}

void ChangeWatcher::failed(const std::wstring& path, int error)
{
    std::lock_guard guard(m_mutex);
    m_platform->fail(path, error);
}
void ChangeWatcher::reportFailures()
{
    std::map<std::wstring, std::map<int, int>> failures;
    {
        std::lock_guard lock(m_mutex);
        for (const auto& path : m_platform->pending) {
            const auto gap = m_platform->gaps.find(path);
            if (gap == m_platform->gaps.end()) continue;
            if (auto root = m_platform->owner(path)) ++failures[root->path][gap->second.error];
        }
        m_platform->pending.clear();
    }
    for (const auto& [root, errors] : failures) {
        int count = 0;
        QByteArray details;
        for (auto [error, n] : errors) {
            count += n;
            if (!details.isEmpty()) details += ", ";
            details += "errno " + QByteArray::number(error) + ": " + QByteArray::number(n);
        }
        qWarning("Directory coverage incomplete: %d %s (%s)", count, count == 1 ? "directory" : "directories", details.constData());
    }
}
void ChangeWatcher::managedByCrawler()
{
    std::lock_guard guard(m_mutex);
    m_platform->managed = true;
}
void ChangeWatcher::skip(const std::wstring& path)
{
    std::lock_guard guard(m_mutex);
    m_platform->skipped.insert(path);
}
ChangeWatcher::Coverage ChangeWatcher::coverage(std::wstring_view path) const
{
    std::lock_guard guard(m_mutex);
    Coverage out;
    for (const auto& [key, gap] : m_platform->gaps)
        if (posix::under(key, path)) out.failed.push_back(key);
    for (const auto& key : m_platform->skipped)
        if (posix::under(key, path)) out.skipped.push_back(key);
    if (auto root = m_platform->owner(std::wstring(path))) {
        out.overflows = root->overflows;
        out.watching = !root->incomplete && out.failed.empty() && root->watches.find(root->path) >= 0;
    } else out.watching = false;
    return out;
}

void ChangeWatcher::run(std::stop_token stop)
{
    std::vector<FsChange> batch;
    auto deliver = Clock::time_point::max();
    bool busy = false; // 上一批很大：多攒一会儿，让一闪而过的文件在批内抵消
    while (!stop.stop_requested()) {
        std::vector<pollfd> fds {{m_platform->event.fd, POLLIN, 0}};
        std::vector<std::shared_ptr<Root>> roots;
        auto next = deliver;
        {
            std::lock_guard guard(m_mutex);
            for (const auto& [key, root] : m_platform->roots) {
                roots.push_back(root);
                fds.push_back({root->queue.fd, POLLIN, 0});
            }
            for (const auto& [key, gap] : m_platform->gaps) next = std::min(next, gap.due);
        }
        const int timeout = next == Clock::time_point::max() ? -1 :
            int(std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(next - Clock::now())).count());
        if (poll(fds.data(), fds.size(), timeout) < 0 && errno == EINTR) continue;
        if (stop.stop_requested()) break;
        if (fds.front().revents) {
            eventfd_t value;
            eventfd_read(m_platform->event.fd, &value);
        }
        {
            std::lock_guard guard(m_mutex);
            for (std::size_t i = 0; i < roots.size(); ++i)
                if (fds[i+1].revents && m_platform->owner(roots[i]->path) == roots[i]) roots[i]->drain(batch, m_platform->managed || m_tell == Tell::Writes);
            for (auto& [path, gap] : m_platform->gaps) {
                if (gap.due > Clock::now()) continue;
                batch.push_back({Kind::Overflow, path, false, true});
                gap.due = Clock::time_point::max();
            }
        }
        if (!batch.empty()) {
            if (deliver == Clock::time_point::max()) deliver = Clock::now() + (busy ? 200ms : 15ms);
            if (deliver <= Clock::now() || batch.size() >= 2048) {
                busy = batch.size() >= 256;
                coalesce(batch);
                bool managed;
                {
                    std::lock_guard lock(m_mutex);
                    managed = m_platform->managed;
                    for (const auto& change : batch) {
                        if (change.kind != Kind::Removed) continue;
                        auto it = m_platform->gaps.lower_bound(change.path);
                        while (it != m_platform->gaps.end() && posix::under(it->first, change.path))
                            it = m_platform->gaps.erase(it);
                    }
                }
                if (!managed)
                    for (auto& c : batch)
                        if (c.kind == Kind::Added && volumeReadyNow(c.path)) enroll(*this, c.path);
                m_handler(std::move(batch));
                batch = {};
                posix::trimHeapSoon();
                deliver = Clock::time_point::max();
            }
        }
    }
}

std::size_t ChangeWatcher::bufferBytes(const std::wstring&) { return 65536; }
std::size_t ChangeWatcher::bufferAfter(std::size_t, bool, unsigned long) { return 65536; }
}
