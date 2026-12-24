    std::vector<ChangeWatcher::Fallback> instead;
    auto table = std::make_shared<LinkWatchTable>();
#include "index/shared/Watcher_BuildWatcher.inc"
                watcher->managedByCrawler();
#include "index/shared/Watcher_Track.inc"
        m_local->tree->watcher.store(watcher);
#include "index/shared/Watcher_Tell.inc"
    if (watcher) {
        for (const auto& root : m_watchRoots)
            watcher->ancestors(root, m_local->tree->real(root));
    }
    const auto watched = watcher ? watcher->roots() : std::vector<std::wstring>{};
