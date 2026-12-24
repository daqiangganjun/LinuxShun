#include "BoundedIo.h"
#include <deque>
#include <mutex>
#include <thread>

namespace ws::posix {
namespace {
struct Pool {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::function<void()>> jobs;
    Pool()
    {
        for (int i = 0; i < 8; ++i)
            std::thread([this] {
                for (;;) {
                    std::unique_lock lock(mutex);
                    cv.wait(lock, [this] { return !jobs.empty(); });
                    auto job = std::move(jobs.front());
                    jobs.pop_front();
                    lock.unlock();
                    job();
                }
            }).detach();
    }
};
}
bool enqueueIo(std::function<void()> task)
{
    static auto* const pool = new Pool;
    {
        std::lock_guard lock(pool->mutex);
        if (pool->jobs.size() >= 64) return false;
        pool->jobs.emplace_back(std::move(task));
    }
    pool->cv.notify_one();
    return true;
}
}
