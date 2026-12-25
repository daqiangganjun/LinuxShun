        {
            std::lock_guard lock(m_local->network.mutex);
            for (const auto& [root, gone] : m_local->network.away) away.push_back({root, FolderStatus::State::Offline});
        }
#include "index/shared/VolumePlan_Offline.inc"
                if (!contains(m_verifyOwed, f))
#include "index/shared/VolumePlan_SelectRoots.inc"
        {
#include "index/shared/VolumePlan_WalkScoped.inc"
                else if ((pass == Pass::Startup && (m_options.rescanOnStartup || !scopeKnown || !m_autoLinks.empty())) || pass == Pass::Walked)
                    toSync.push_back(i);
#include "index/shared/VolumePlan_SelectWalk.inc"
            return std::ranges::any_of(scoped, [&](auto i) { return posix::under(f, volumes[i].root); });
#include "index/shared/VolumePlan_FilterOwed.inc"
    if (pruneLinks) {
#include "index/shared/VolumePlan_EnsureWatcher.inc"
    if (fromSnapshot && !m_options.rescanOnStartup && scopeKnown)
        m_local->tree->watchExisting(*index(), stop);
