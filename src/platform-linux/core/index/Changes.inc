    const auto stillThere = [](const std::wstring&) { return false; };
    const auto report = qScopeGuard([this] {
        if (!m_running.load())
            if (auto watcher = m_watcher.load()) watcher->reportFailures();
    });
    std::vector<std::wstring> retry;
    std::erase_if(changes, [&](const FsChange& c) {
        if (c.retry) retry.push_back(c.path);
        return c.retry;
    });
    if (!retry.empty()) {
        std::lock_guard guard(m_journalMutex);
        for (const auto& path : retry)
            if (!contains(m_verifyOwed, path)) m_verifyOwed.push_back(path);
        QMetaObject::invokeMethod(this, [this] { walkOwedFolders(); }, Qt::QueuedConnection);
    }
    {
        std::unique_lock paths(m_local->tree->mutex);
        for (const auto& change : changes) {
            if (change.kind == Kind::Removed || change.kind == Kind::RenamedFrom)
                m_local->tree->forget(change.path);
        }
    }
#include "index/shared/Changes_TranslateChanges.inc"
            std::move(changes), [&](std::wstring_view path) -> const std::vector<std::wstring>& {
                const auto& root = scope->on(path);
                return root.empty() ? scope->all() : root;
            },
#include "index/shared/Changes_OnChanges.inc"
#include "index/shared/Changes_Dirty.inc"
    const bool wakeForPrune = autoLinkTouched;
    const bool wakeForLinks = !links.empty();
#include "index/shared/Changes_TrackLinks.inc"
    m_local->renames += std::ranges::count_if(changes, [](const auto& c) { return c.kind == Kind::RenamedTo; });
    const bool cleanNames = m_local->renames >= kMinCompactSlots;
    if (cleanNames) m_local->renames = 0;
    compactIfWasteful(cleanNames);
#include "index/shared/Changes_NeedLinkPass.inc"
#include "index/shared/Changes_TakeLinksMade.inc"
    if (prune)
#include "index/shared/Changes_PruneGone.inc"
    if (!links.empty())
#include "index/shared/Changes_Recheck.inc"
            if (!nested.empty())
