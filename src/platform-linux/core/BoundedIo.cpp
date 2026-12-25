#include "BoundedIo.h"
#include "../network/Mounted.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace ws::posix {
namespace {
using Clock = std::chrono::steady_clock;
constexpr int kLocalThreads = 8, kNetworkThreads = 3;
constexpr auto kStuck = std::chrono::seconds(5);

struct Pool {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::function<void()>> jobs;
    std::vector<Clock::time_point> since; // 各线程手上的任务从何时开始，空闲为 max
    explicit Pool(int threads) : since(std::size_t(threads), Clock::time_point::max())
    {
        for (int i = 0; i < threads; ++i)
            std::thread([this, i] {
                for (;;) {
                    std::unique_lock lock(mutex);
                    since[std::size_t(i)] = Clock::time_point::max();
                    cv.wait(lock, [this] { return !jobs.empty(); });
                    auto job = std::move(jobs.front());
                    jobs.pop_front();
                    since[std::size_t(i)] = Clock::now();
                    lock.unlock();
                    job();
                }
            }).detach();
    }
    bool stuck() const // mutex
    {
        const auto now = Clock::now();
        return std::ranges::all_of(since, [&](auto at) { return at != Clock::time_point::max() && now - at > kStuck; });
    }
};
struct Pools {
    std::mutex mutex;
    std::map<std::wstring, Pool*> network; // 不销毁：线程可能正卡在内核里
};
Pools& pools()
{
    static auto* const all = new Pools;
    return *all;
}
Pool* networkPool(const std::wstring& lane, bool make)
{
    std::lock_guard lock(pools().mutex);
    auto& pool = pools().network[lane];
    if (!pool && make) pool = new Pool(kNetworkThreads);
    return pool;
}
}

bool enqueueIo(std::function<void()> task, const std::wstring& lane)
{
    static auto* const local = new Pool(kLocalThreads);
    Pool* const pool = lane.empty() ? local : networkPool(lane, true);
    {
        std::lock_guard lock(pool->mutex);
        if (pool->jobs.size() >= 64 || (!lane.empty() && pool->stuck())) return false;
        pool->jobs.emplace_back(std::move(task));
    }
    pool->cv.notify_one();
    return true;
}

std::wstring ioLane(std::wstring_view path) { return mounted::lane(path); }

bool ioStuck(std::wstring_view path)
{
    const auto lane = ioLane(path);
    Pool* const pool = lane.empty() ? nullptr : networkPool(lane, false);
    if (!pool) return false;
    std::lock_guard lock(pool->mutex);
    return pool->stuck();
}
}
