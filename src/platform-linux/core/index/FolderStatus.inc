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
    return current;
#include "index/shared/FolderStatus_ScheduledVerify.inc"
    const ShareScan time{property("scheduled").toBool(),property("scanFrom").toInt(),property("scanUntil").toInt()};
    if (!time.allows(QTime::currentTime().msecsSinceStartOfDay()/60000)) return;
#include "index/shared/FolderStatus_Due.inc"
    if (!m_running.load())
#include "index/shared/FolderStatus_Backoff.inc"
#include "index/shared/FolderStatus_SetFolderStates.inc"
    if (access && access->kind() != ntfs::VolumeAccess::Kind::None) { unsupported("NTFS volume access"); return; }
