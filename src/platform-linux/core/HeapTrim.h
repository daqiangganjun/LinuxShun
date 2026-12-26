#pragma once
#include <QtGlobal>
#include <chrono>
#include <condition_variable>
#include <malloc.h>
#include <mutex>
#include <thread>

namespace ws::posix {
// 上游靠清空工作集归还内存；glibc 释放的内存默认留在各线程的分配区里，要 malloc_trim 才交回系统。
// 扫描、成批变化之后分配区里会积下几百 MB。安静 20 秒后归还一次，一直不安静则最多拖 2 分钟。
inline void trimHeapSoon()
{
    using Clock = std::chrono::steady_clock;
    struct Trimmer {
        std::mutex mutex;
        std::condition_variable_any changed;
        Clock::time_point due = Clock::time_point::max(), latest {};
        std::jthread thread {[this](std::stop_token stop) {
            std::unique_lock lock(mutex);
            while (!stop.stop_requested()) {
                if (due == Clock::time_point::max()) {
                    changed.wait(lock, stop, [this] { return due != Clock::time_point::max(); });
                } else if (const auto at = due; Clock::now() < at) {
                    changed.wait_until(lock, stop, at, [] { return false; });
                } else {
                    due = Clock::time_point::max();
                    lock.unlock();
                    if (mallinfo2().fordblks > std::size_t {16} << 20) malloc_trim(0);
                    lock.lock();
                }
            }
        }};
    };
    static const auto delay = [] {
        bool set = false;
        const int ms = qEnvironmentVariableIntValue("LINUXSHUN_TRIM_MS", &set);
        return std::chrono::milliseconds(set ? ms : 20'000);
    }();
    static Trimmer trimmer;
    const std::lock_guard lock(trimmer.mutex);
    const auto now = Clock::now();
    const bool idle = trimmer.due == Clock::time_point::max();
    if (idle) trimmer.latest = now + delay * 6;
    trimmer.due = std::min(now + delay, trimmer.latest);
    if (idle) trimmer.changed.notify_one();
}
}
