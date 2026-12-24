#include "FileIndex.h"
#include <sys/mman.h>
#include <unistd.h>

namespace ws {
std::size_t FileIndex::defaultPrivateBudget() noexcept
{
    const auto pages = sysconf(_SC_AVPHYS_PAGES);
    return pages > 0 ? std::clamp<std::size_t>(pages * sysconf(_SC_PAGESIZE) / 32, 16u << 20, 128u << 20) : 64u << 20;
}

std::size_t FileIndex::prefetchSearch() const noexcept
{
    std::size_t bytes = 0;
    const auto cap = std::max(0L, sysconf(_SC_AVPHYS_PAGES)) * sysconf(_SC_PAGESIZE) / 4;
    const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    try {
        for (auto [address, size] : searchBlocks()) {
            if (bytes + size > cap) break;
            auto base = reinterpret_cast<std::uintptr_t>(address);
            const auto offset = base % page;
            if (madvise(reinterpret_cast<void*>(base - offset), size + offset, MADV_WILLNEED) == 0)
                bytes += size;
        }
    } catch (const std::bad_alloc&) {}
    return bytes;
}
} // namespace ws
