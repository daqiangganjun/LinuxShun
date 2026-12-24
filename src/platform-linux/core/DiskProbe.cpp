#include "PosixPath.h"
#include "Unc.h"
#include "Win32Util.h"

#include <QFile>
#include <QStorageInfo>
#include <sys/stat.h>
#include <fcntl.h>

namespace ws::unc {
namespace {
std::uint64_t ticks(const statx_timestamp& time)
{
    return (time.tv_sec + 11644473600LL) * 10000000LL + time.tv_nsec / 100;
}

unsigned long localStat(std::wstring_view input, bool* dir, std::int64_t* size,
                        std::uint64_t* modified, std::uint64_t* created)
{
    if (!input.starts_with(L"/") || input.find(L'\0') != std::wstring_view::npos)
        return ERROR_NOT_SUPPORTED;
    const auto path = QString::fromWCharArray(input.data(), input.size());
    struct statx st {};
    if (statx(AT_FDCWD, posix::native(path).constData(), AT_STATX_DONT_SYNC,
            STATX_TYPE | STATX_SIZE | STATX_MTIME | STATX_BTIME, &st)) {
        if (errno != ENOENT && errno != ENOTDIR)
            return ERROR_ACCESS_DENIED;
        // 离线的挂载点可能已退回根卷，无法确认时保留条目。
        if (path.startsWith(u"/media/") || path.startsWith(u"/mnt/") || path.startsWith(u"/run/media/")) {
            const QStorageInfo volume(path);
            if (!volume.isReady() || volume.isRoot())
                return ERROR_NOT_SUPPORTED;
        }
        return ERROR_FILE_NOT_FOUND;
    }
    if (dir) *dir = S_ISDIR(st.stx_mode);
    if (size) *size = S_ISDIR(st.stx_mode) ? -1 : std::int64_t(st.stx_size);
    if (modified) *modified = (st.stx_mask & STATX_MTIME) ? ticks(st.stx_mtime) : 0;
    if (created) *created = (st.stx_mask & STATX_BTIME) ? ticks(st.stx_btime) : 0;
    return ERROR_SUCCESS;
}
}

DiskProbe DiskProbe::windows() { return {.stat = localStat}; }

PathProbeResult probePath(std::wstring_view path, const DiskProbe& probe)
{
    PathProbeResult result;
    if (!probe.stat)
        return result;
    auto error = probe.stat(path, &result.isDir, &result.size, &result.writtenTicks, &result.createdTicks);
    if (error != ERROR_SUCCESS)
        return {.gone = error == ERROR_FILE_NOT_FOUND || error == 3};
    result.found = true;
    return result;
}
}
