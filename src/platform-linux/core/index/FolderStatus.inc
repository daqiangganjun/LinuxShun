    auto current = [&] { std::lock_guard lock(m_foldersMutex); return m_folderStatus; }();
    if (auto watcher = m_watcher.load()) {
        for (auto& status : current) {
            auto coverage = watcher->coverage(status.path);
            status.watching = coverage.watching && status.state == FolderStatus::State::Ready;
            status.failed = status.state == FolderStatus::State::Ready ? coverage.failed.size() : std::max(status.failed, coverage.failed.size());
            status.unreadablePaths = std::move(coverage.failed);
            status.skippedMounts = std::move(coverage.skipped);
            status.overflows = coverage.overflows;
        }
    }
    {
        std::lock_guard lock(m_local->network.mutex);
        for (auto& status : current) {
            status.network = m_local->network.roots.contains(status.path);
            if (status.network) status.watching = false;
        }
    }
    return current;
#include "index/shared/FolderStatus_ScheduledVerify.inc"
    const ShareScan time{property("scheduled").toBool(),property("scanFrom").toInt(),property("scanUntil").toInt()};
    if (!time.allows(QTime::currentTime().msecsSinceStartOfDay()/60000)) return;
    if (m_stopped || m_running.load() || state() != State::Ready) return;
    {
        // 网络目录收不到改动通知，按“服务器不会通知变化”的间隔核对。
        auto statuses = folderStatuses();
        std::erase_if(statuses, [](const auto& s) { return !s.network; });
        const auto every = std::chrono::duration_cast<std::chrono::hours>(m_options.shares.verifyEveryUnwatched);
        std::lock_guard lock(m_journalMutex);
        for (const auto& f : foldersDue(statuses, every, secondsNow(), [] { return win32::userAway(); }))
            if (diskHere(f) && !contains(m_verifyOwed, f)) m_verifyOwed.push_back(f);
        if (!m_verifyOwed.empty()) QMetaObject::invokeMethod(this, [this] { walkOwedFolders(); }, Qt::QueuedConnection);
    }
#include "index/shared/FolderStatus_Due.inc"
    if (!m_running.load())
#include "index/shared/FolderStatus_Backoff.inc"
#include "index/shared/FolderStatus_SetFolderStates.inc"
    if (access && access->kind() != ntfs::VolumeAccess::Kind::None) { unsupported("NTFS volume access"); return; }
