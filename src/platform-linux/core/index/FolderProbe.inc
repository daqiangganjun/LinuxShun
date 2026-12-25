#include "index/shared/FolderProbe_Presence.inc"
    return posix::bounded([path] {
        posix::Fd fd(posix::openPath(posix::native(path), O_DIRECTORY | O_RDONLY));
        if (fd.fd >= 0) return Presence::Folder;
        return errno == ENOENT || errno == ENOTDIR ? Presence::Missing : Presence::Unknown;
    }, {}, 4s, posix::ioLane(path)).value_or(Presence::Unknown);
#include "index/shared/FolderProbe_OnDisk.inc"
    return {probePath(path), std::wstring(posix::leaf(path))};
#include "index/shared/FolderProbe_FoldersAbove.inc"
    for (auto at = path.find(L'/', root.size() + 1); at != path.npos; at = path.find(L'/', at + 1))
#include "index/shared/FolderProbe_AddParent.inc"
