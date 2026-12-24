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
        }
        ranOut();
    });
#include "index/shared/Lifecycle_Run.inc"
    const bool listedForScope = false;
    std::vector<UnreadyVolume> unready;
    m_local->tree->select(scope->all());
    auto volumes = listLocalVolumes(true, suspended, scope->all(), &unready);
    for (const auto& f : scope->all()) {
        if (stop.stop_requested()) return;
        if (m_local->tree->bindRoot(f) && !contains(rewalk, f)) rewalk.push_back(f);
    }
