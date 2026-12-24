#pragma once
#include <mutex>
#include <set>
namespace ws {
inline thread_local bool deferMountRead = false;
namespace watchLimits {
inline std::mutex mutex;
inline std::set<const void*> limited;
inline void set(const void* watcher, bool value)
{
    std::lock_guard guard(mutex);
    if (value) limited.insert(watcher);
    else limited.erase(watcher);
}
inline bool reached(const void* watcher)
{
    std::lock_guard guard(mutex);
    return limited.contains(watcher);
}
}
}
