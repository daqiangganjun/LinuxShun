    if (auto watcher = m_watcher.load()) watcher->shutdown();
#include "index/shared/Lifecycle_Close.inc"
    setProperty("available", false);
#include "index/shared/Lifecycle_StopWorker.inc"
    {
        std::lock_guard lock(m_filesMutex);
        m_local->stable = false;
    }
    setRefreshing(true);
    m_contentIndexer->pause();
#include "index/shared/Lifecycle_Launch.inc"
    const auto ran = qScopeGuard([this, stop] {
        if (!stop.stop_requested()) {
            if (auto watcher = m_watcher.load()) watcher->reportFailures();
            m_local->stable = true;
            setRefreshing(false);
            m_contentIndexer->resume();
            m_contentIndexer->volumesChanged();
            if (m_dirty && m_local->lock.fd >= 0) saveSnapshot(false);
            posix::trimHeapSoon();
        }
        if (!stop.stop_requested()) scheduleNetworkRetry();
        ranOut();
    });
#include "index/shared/Lifecycle_Run.inc"
    const bool listedForScope = false;
    std::vector<UnreadyVolume> unready;
    m_local->tree->select(scope->all());
    auto volumes = listLocalVolumes(true, suspended, scope->all(), &unready);
    for (const auto& f : scope->all()) {
        if (stop.stop_requested()) return;
        if (m_local->tree->bindRoot(f, stop) && !contains(rewalk, f)) rewalk.push_back(f);
    }
    // 断开的网络目录与正在弹出的磁盘同样处理：不去读，条目保留。
    for (const auto& f : checkNetworkFolders(*scope, m_index.load().get(), stop))
        if (!contains(rewalk, f)) rewalk.push_back(f);
    if (stop.stop_requested()) return;
    {
        std::lock_guard lock(m_local->network.mutex);
        for (const auto& [root, away] : m_local->network.away) {
            // 下面的公共代码按 previous 把停用的磁盘放回 volumes。
            suspended.push_back(root);
            std::erase_if(volumes, [&](const VolumeInfo& v) { return v.root == root; });
            if (std::ranges::none_of(previous, [&](const VolumeInfo& v) { return v.root == root; })) {
                previous.push_back({root});
                previousJournals.emplace_back();
            }
        }
    }
