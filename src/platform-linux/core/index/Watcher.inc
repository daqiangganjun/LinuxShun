    std::vector<ChangeWatcher::Fallback> instead;
    auto table = std::make_shared<LinkWatchTable>();
#include "index/shared/Watcher_BuildWatcher.inc"
                watcher->managedByCrawler();
#include "index/shared/Watcher_Track.inc"
        m_local->tree->watcher.store(watcher);
#include "index/shared/Watcher_Tell.inc"
    if (watcher) {
        for (const auto& root : m_watchRoots)
            if (const auto disk = m_local->tree->real(root); !mounted::network(disk)) // 网络挂载的变化看挂载表
                watcher->ancestors(root, disk);
    }
    const auto watched = watcher ? watcher->roots() : std::vector<std::wstring>{};
