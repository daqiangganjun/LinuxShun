    return index.findPath(path);
#include "index/shared/ScopeStorage_ScopeFileMetadata.inc"
    struct stat info {};
    if (::lstat(posix::native(path), &info) || !S_ISREG(info.st_mode)) return {};
    return std::pair {std::uint64_t(info.st_size), std::int64_t(info.st_mtim.tv_sec * 1000000000LL + info.st_mtim.tv_nsec)};
#include "index/shared/ScopeStorage_EncodeScope.inc"
    posix::Output out(scopeFileOf(snapshotPath));
#include "index/shared/ScopeStorage_DecodeScope.inc"
    if (posix::openForLoad(in) != posix::Read::Opened || !posix::owned(in.handle())) {
