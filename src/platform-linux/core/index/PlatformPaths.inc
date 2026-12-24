std::uint32_t folderRecord(const std::wstring&) { return 0; }
#include "index/shared/PlatformPaths_SplitPath.inc"
    const auto slash = path.find_last_of(L'/');
#include "index/shared/PlatformPaths_SplitName.inc"
    return {path.substr(0, std::max<std::size_t>(1, slash)), path.substr(slash + 1)};
#include "index/shared/PlatformPaths_ToUtf8.inc"
    return posix::raw(s);
#include "index/shared/PlatformPaths_IsUnder.inc"
    return path != dir && posix::under(path, dir);
#include "index/shared/PlatformPaths_IsDriveRoot.inc"
    return path == L"/";
#include "index/shared/PlatformPaths_ToolFolder.inc"
    if (path.starts_with(L'/')) return path;
#include "index/shared/PlatformPaths_VolumeOrGuid.inc"
bool linkTargetMissing(const std::wstring& path) { return directoryLinkTarget(path).empty(); }
std::wstring realLocation(std::wstring_view path) { return posix::canonical(path, true); }
#include "index/shared/PlatformPaths_CrawlThreads.inc"
    return 3;
