        std::erase_if(folders, [&](const auto& f) {
            return std::ranges::none_of(scope->all(), [&](const auto& root) { return posix::under(f, root); });
        });
        markNetworkFolders(index, folders);
#include "index/shared/Verify_CheckFolder.inc"
                } else if (const Presence presence = presenceOf(m_local->tree->real(path)); presence == Presence::Unknown) {
#include "index/shared/Verify_VerifyLater.inc"
            if (!firstBuild) contentUnsureOf(path);
#include "index/shared/Verify_WalkFolders.inc"
                const bool missing = presenceOf(m_local->tree->real(path)) == Presence::Missing;
                const bool brokenLink = false;
