# 同一编译单元内跨系统分支的共用部分。锚点必须唯一，合并上游后若边界移动就复核。
# 仅取原样代码。按职责分组，与 index/*.inc 的同名 include 对应。
set(origin "${core}/IndexService.cpp")
file(READ "${origin}" original)
function(index_block name first after)
    foreach(anchor IN ITEMS first after)
        string(FIND "${original}" "${${anchor}}" start)
        string(FIND "${original}" "${${anchor}}" last REVERSE)
        if(start LESS 0 OR NOT start EQUAL last)
            message(FATAL_ERROR "Review IndexService.cpp boundary for ${name}: ${anchor}")
        endif()
    endforeach()
    upstream_block("index/shared/${name}" "${origin}" "${first}" "${after}")
endfunction()
index_block(Headers_Includes [=[#include "SaveDue.h"]=] [=[#include <winioctl.h>]=])
index_block(PlatformPaths_SplitPath [=[std::pair<std::wstring_view, std::wstring_view> splitPath(std::wstring_view path)]=] [=[    const std::size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring_view::npos)]=])
index_block(PlatformPaths_SplitName [=[    if (slash == std::wstring_view::npos)
        return {path, {}};]=] [=[    return {path.substr(0, slash), path.substr(slash + 1)};]=])
index_block(PlatformPaths_ToUtf8 [=[}

std::string toUtf8(std::wstring_view s)]=] [=[    return wtf8::fromUtf16(wtf8::view(s));]=])
index_block(PlatformPaths_IsUnder [=[}

bool isUnder(std::wstring_view path, std::wstring_view dir)]=] [=[    return path.size() > dir.size() && path[dir.size()] == L'\\']=])
index_block(PlatformPaths_IsDriveRoot [=[}

// "C:", as Settings::crawlRules() writes a drive's root.]=] [=[    return path.size() == 2 && path[1] == L':';]=])
index_block(PlatformPaths_ToolFolder [=[}

// Whether a folder above `path` is one the crawler ranks low by a rule]=] [=[    return path.size() >= 2 && path[1] == L':' ? path.substr(0, 2) : std::wstring_view {};]=])
index_block(PlatformPaths_VolumeOrGuid [=[    return path.size() >= 2 && path[1] == L':' ? path.substr(0, 2) : std::wstring_view {};]=] [=[std::wstring normalizeTargetPath(std::wstring path)]=])
index_block(PlatformPaths_CrawlThreads [=[bool leadsBack(std::wstring_view link, std::wstring_view target, std::span<const std::wstring> outer)]=] [=[    return std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 2, 8);]=])
index_block(FolderProbe_Presence [=[Presence presenceOf(const std::wstring& path)]=] [=[    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (::GetFileAttributesExW(win32::longPath(path).c_str(), GetFileExInfoStandard, &data))]=])
index_block(FolderProbe_OnDisk [=[}

// A folder as it is on disk, and its name as the disk spells it: a chosen]=] [=[    OnDisk d;]=])
index_block(FolderProbe_FoldersAbove [=[}

// The folders between a volume's root and `path`: "C:", "C:\a\b\c" -> "C:\a", "C:\a\b".]=] [=[    for (std::size_t at = path.find(L'\\', root.size() + 1); at != std::wstring_view::npos; at = path.find(L'\\', at + 1))]=])
index_block(FolderProbe_AddParent [=[        out.emplace_back(path.substr(0, at));]=] [=[#else
#include "index/FolderProbe.inc"]=])
index_block(ScopeStorage_ScopeFileMetadata [=[}

using FolderState = IndexService::FolderStatus::State;]=] [=[    WIN32_FILE_ATTRIBUTE_DATA data {};
    if (!::GetFileAttributesExW(win32::longPath(QDir::toNativeSeparators(path).toStdWString()).c_str(),]=])
index_block(ScopeStorage_EncodeScope [=[}

QString scopeFileOf(const QString& snapshotPath)]=] [=[    QSaveFile out(scopeFileOf(snapshotPath));]=])
index_block(ScopeStorage_DecodeScope [=[    return out.open(QIODevice::WriteOnly) && out.write(json) == json.size() && out.commit();]=] [=[    if (!in.open(QIODevice::ReadOnly)) {]=])
index_block(Initialize_LinkWatchTable [=[struct IndexService::LinkWatchTable {]=] [=[IndexService::IndexService(QString folder, Options options, QObject* parent)]=])
index_block(Initialize_Constructor [=[IndexService::IndexService(QString folder, Options options, QObject* parent)]=] [=[    m_access.store(m_options.volumeAccess ? m_options.volumeAccess : std::make_shared<ntfs::DirectVolumeAccess>());]=])
index_block(Initialize_Hidden [=[    m_hidden.store(hiddenOf(m_options.hidden));
    m_crawler.store(std::make_shared<const Crawler>(m_options.rules));]=] [=[    m_crawler.store(std::make_shared<const Crawler>(m_options.rules));
    m_scope.store(std::make_shared<const Scope>(m_options.folders, m_options.extraFolders));]=])
index_block(Initialize_Scope [=[    m_scope.store(std::make_shared<const Scope>(m_options.folders, m_options.extraFolders));]=] [=[    m_index.store(std::make_shared<FileIndex>());]=])
index_block(Initialize_Content [=[    m_content = std::make_shared<ContentIndex>(indexfolder::contentPath(m_folder));]=] [=[    ShareIndexer::Source shareSource;]=])
index_block(Initialize_Shares [=[    // Shares go in once the local index is there: loaded, or read the first time.]=] [=[#else
#include "IndexInit.inc"]=])
index_block(Options_Start [=[    m_accessDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(m_options.accessWaitMs);]=] [=[    m_displayNamesWorker = std::jthread([this](std::stop_token stop) { displayNamesLoop(stop); });]=])
index_block(Options_Rebuild [=[    prewarmSoon(kPrewarmAfterStart);
}]=] [=[}

void IndexService::setOptions(Options options)]=])
index_block(Options_SetOptions [=[}

void IndexService::setOptions(Options options)]=] [=[    if (!(options.content == m_options.content)) {]=])
index_block(Options_Content [=[    if (!(options.content == m_options.content)) {]=] [=[        if (scopeChanged)]=])
index_block(Options_Pause [=[        if (scopeChanged)]=] [=[    }
    if (options.contentWhenIdle != m_options.contentWhenIdle) {]=])
index_block(Options_Idle [=[    }
    if (options.contentWhenIdle != m_options.contentWhenIdle) {]=] [=[    }
    if (!(options.shares == m_options.shares)) {]=])
index_block(Options_Shares [=[    }
    if (!(options.shares == m_options.shares)) {]=] [=[        if (contentChanged) // a share's contents turned on or off: read, or let go at once (not 2 minutes later)]=])
index_block(Options_RuleChanges [=[        if (contentChanged) // a share's contents turned on or off: read, or let go at once (not 2 minutes later)]=] [=[    if (rulesChanged) {]=])
index_block(Options_UpdateRules [=[    if (rulesChanged) {]=] [=[    m_crawler.store(std::make_shared<const Crawler>(m_options.rules));
    bool scopeNeedsReplace = false;]=])
index_block(Options_ReplaceScope [=[    bool scopeNeedsReplace = false;]=] [=[    launch(Pass::Volumes);
}

void IndexService::setScope(std::optional<std::vector<std::wstring>> folders)]=])
index_block(Options_StartPass [=[    launch(Pass::Volumes);
}

void IndexService::setScope(std::optional<std::vector<std::wstring>> folders)]=] [=[    if (m_stopped || folders == m_options.folders)]=])
index_block(Options_StopWorker [=[    if (m_stopped || folders == m_options.folders)]=] [=[    m_options.folders = std::move(folders);]=])
index_block(Options_SetScope [=[    m_options.folders = std::move(folders);]=] [=[#else
#include "index/Options.inc"]=])
index_block(FolderStatus_ScheduledVerify [=[}

void IndexService::verifyFolder(const std::wstring& path)]=] [=[    // Not while a pass is under way]=])
index_block(FolderStatus_Due [=[    // Not while a pass is under way]=] [=[    if (m_running.load())]=])
index_block(FolderStatus_Backoff [=[        launch(Pass::Volumes);
}

void IndexService::resyncFoldersSoon(bool lost)]=] [=[            if (path.size() == 2)]=])
index_block(FolderStatus_SetFolderStates [=[            statuses.push_back(std::move(s));]=] [=[#else
#include "index/FolderStatus.inc"]=])
index_block(Lifecycle_Close [=[    m_shares->requestStop();]=] [=[}

void IndexService::stopWorker()]=])
index_block(Lifecycle_StopWorker [=[}

void IndexService::stopWorker()]=] [=[    m_running = true;]=])
index_block(Lifecycle_Launch [=[    m_running = true;]=] [=[    const auto ran = qScopeGuard([this] { ranOut(); });]=])
index_block(Lifecycle_Run [=[    const auto crawler = this->crawler();
    auto scope = this->scope(); // with the links in scope.json, once that is read (GitHub #350)]=] [=[    const bool listedForScope = !m_options.includeRemovable && !m_options.selectedDrives]=])
index_block(Load_MatchVolumes [=[            for (std::size_t i = 0; i < volumes.size(); ++i) {
                for (std::size_t j = 0; j < contents->volumes.size(); ++j) {]=] [=[            bool addedMissing = false;]=])
index_block(Load_RestoreContent [=[            // Drives that are gone (or hold another disk now) leave the snapshot.]=] [=[            contents->attachment = decltype(contents->attachment)();]=])
index_block(Load_PublishSnapshot [=[            contents->attachment = decltype(contents->attachment)();]=] [=[            scheduleDisplayNameRefresh(true);]=])
index_block(Load_RestoreScope [=[            // The volumes and their journal positions are known from here]=] [=[            m_autoLinks = scopeFile && scopeFile->links ? std::move(*scopeFile->links) : std::vector<std::wstring> {};]=])
index_block(Load_KnownVolumes [=[        } else {
            m_content->restore({}, 0); // clears out segment files nothing refers to]=] [=[    awaitAccess(stop, volumes, journals, known);]=])
index_block(VolumePlan_Offline [=[        }
        setFolderStates(away);]=] [=[                if (f.size() > 2 && !contains(m_verifyOwed, f))]=])
index_block(VolumePlan_SelectRoots [=[                    m_verifyOwed.push_back(f);]=] [=[        journalInfo[i] = volumes[i].ntfs ? access->queryJournal(volumes[i].root, volumes[i].serial) : std::nullopt;]=])
index_block(VolumePlan_WalkScoped [=[            // Followed through its journal until now (the snapshot's position,]=] [=[                else if (pass == Pass::Startup && (m_options.rescanOnStartup || linkFlagsMissing))]=])
index_block(VolumePlan_SelectWalk [=[                continue;
            }
            // GitHub #52: whole again, after it held its chosen folders only.]=] [=[            return std::any_of(scoped.begin(), scoped.end(), [&](std::size_t i) { return contains(scopedOn(volumes[i]), f); });]=])
index_block(VolumePlan_FilterOwed [=[        };
        for (const std::wstring& f : m_verifyOwed) {]=] [=[    if (pruneLinks && !scope->set()) {]=])
index_block(VolumePlan_EnsureWatcher [=[        const bool removedUnwanted = pruneUnwantedAutoLinks();]=] [=[#else
#include "index/VolumePlan.inc"]=])
index_block(LocalPass_Sync [=[    bool owed = false; // chosen folders owed a walk (GitHub #52)]=] [=[    for (const std::size_t i : toSync) {]=])
index_block(Prepare_RuleWalk [=[                    continue;
                const auto inherited = static_cast<std::uint8_t>(index->scan(parent).flags & EntryFlag::Inherited);]=] [=[            c.excluded = crawler.isExcludedPath(path); // the exclusion wins (design 2.4)]=])
index_block(Prepare_CheckExcluded [=[            if (!c.excluded) {]=] [=[                c.presence = presenceOf(path);]=])
index_block(Prepare_PlanScope [=[            }
            chosen.push_back(std::move(c));]=] [=[                if (c.excluded) {]=])
index_block(Prepare_KeepOnFailure [=[                if (c.excluded) {]=] [=[                EntryId e = rootId;]=])
index_block(Prepare_EndRoot [=[            }
            // What is neither in a chosen folder nor on the way to one.]=] [=[            if (prune)]=])
index_block(Verify_CheckFolder [=[        if (folders.empty())]=] [=[                } else if (const Presence presence = presenceOf(path); presence == Presence::Unknown) {]=])
index_block(Verify_VerifyLater [=[                    state = State::Unreadable;
                } else if (presence == Presence::Folder && contains(m_placed, path)) {]=] [=[            setFolderStates({{path, State::Verifying}});]=])
index_block(Verify_WalkFolders [=[            setFolderStates({{path, State::Verifying}});]=] [=[                const bool missing = presenceOf(path) == Presence::Missing;]=])
index_block(Walk_SelectFolders [=[                   !chosen.empty()) {]=] [=[    {
        const auto done = [&](std::size_t i, bool read, std::vector<std::wstring> found) {]=])
index_block(Walk_BeginWalk [=[    bool completed = !stop.stop_requested();]=] [=[        completed = walkFolders(stop, *index, *crawler, std::move(folders), firstBuild);]=])
index_block(Walk_WalkVolumes [=[    if (completed && !walks.empty()) {]=] [=[    if (completed && !linksRead.empty() && takeLinks(stop, linksRead, links, false))]=])
index_block(Walk_ReplayJournal [=[    {
        auto lock = index->writeLock();]=] [=[    setRefreshing(false);]=])
index_block(Walk_CheckComplete [=[    if (!completed)
        return false; // stopped: a half-built index is never marked ready or saved]=] [=[    if (!linksMade.empty() && !this->scope()->set())]=])
index_block(Walk_Compact [=[        takeLinks(stop, {}, linksMade, true);]=] [=[    ::HeapCompact(::GetProcessHeap(), 0); // hand scratch memory back to the OS]=])
index_block(Walk_Ready [=[    m_dirty = true;
    setState(State::Ready);]=] [=[    scheduleDisplayNameRefresh(true);
    // Never waits for the files, which a move holds for a while: the GUI]=])
index_block(Walk_EndSync [=[    return true;
}

bool IndexService::streamFromMft(const VolumeInfo& volume, EntryId root, const Crawler& crawler, bool lowPriority,]=] [=[bool IndexService::streamFromMft(const VolumeInfo& volume, EntryId root, const Crawler& crawler, bool lowPriority,]=])
index_block(Links_NoTarget [=[    if (check.target.empty()) {]=] [=[        check.error = ::GetLastError();]=])
index_block(Links_CheckTarget [=[        check.verdict = LinkVerdict::Unreadable;]=] [=[    if (!outer.empty() && leadsBack(link, target, outer)) {]=])
index_block(Links_UncTarget [=[    if (unc::isUnc(target)) {]=] [=[    const std::wstring_view root = volumeOf(target);]=])
index_block(Links_PruneUnwanted [=[    return check;
}]=] [=[    std::erase_if(gone, [&](const std::wstring& link) {]=])
index_block(Links_PruneGone [=[    if (gone.empty())
        return false;
    bool changed = false;]=] [=[    QJsonObject out {{u"result"_s, verdictName(check.verdict)}, {u"on"_s, QString::fromWCharArray(link.data(), static_cast<qsizetype>(volumeOf(link).size()))}};]=])
index_block(Links_LinkError [=[    if (check.error)]=] [=[    const std::wstring& target = check.target;
    if (target.starts_with(LR"(\\?\)")) {
        out.insert(u"to"_s, u"volume without a letter"_s);]=])
index_block(Links_TakeLinks [=[    return out;
}

} // namespace]=] [=[    std::vector<std::wstring> wanted;]=])
index_block(Links_CheckLinkResults [=[    std::vector<std::wstring> wanted;]=] [=[        if (check.verdict == LinkVerdict::Wanted)]=])
index_block(Links_LinksOnRoot [=[    }
    if (!found.empty() || !read.empty()) {]=] [=[        return std::ranges::any_of(read, [&](const std::wstring& root) { return win32::equalsIgnoreCase(volumeOf(link), root); });]=])
index_block(Links_LimitAndMerge [=[    };
    std::vector<std::wstring> kept = wanted;]=] [=[        if (next == m_autoLinks)]=])
index_block(Links_SaveLinks [=[            return false;
        m_autoLinks = std::move(next);]=] [=[    replaceScope();
    ensureWatcher(); // a link is watched by itself: its volume's watch or journal stops at it]=])
index_block(Links_FinishLinks [=[    return true;
}

bool IndexService::catchUp(Followed& f, std::stop_token stop)]=] [=[bool IndexService::catchUp(Followed& f, std::stop_token stop)]=])
index_block(Watcher_BuildWatcher [=[    std::shared_ptr<ChangeWatcher> watcher;]=] [=[                m_watcher.store(watcher);]=])
index_block(Watcher_Track [=[                m_watcher.store(watcher);]=] [=[        const std::vector<std::wstring> current = watcher->roots();]=])
index_block(Watcher_Tell [=[        const std::vector<std::wstring> current = watcher->roots();]=] [=[    const std::vector<std::wstring> watched = watcher ? watcher->roots() : std::vector<std::wstring> {};]=])
index_block(Changes_TranslateChanges [=[    // GitHub #532: translate target-volume events into alias paths BEFORE]=] [=[            std::move(changes), [&](std::wstring_view root) -> const std::vector<std::wstring>& { return scope->on(root); },]=])
index_block(Changes_OnChanges [=[            stillThere);]=] [=[    if (std::ranges::any_of(changes, [](const FsChange& c) {]=])
index_block(Changes_Dirty [=[    // Win顺 writing in its own folders (in the index when asked for) is no]=] [=[    const bool wakeForPrune = autoLinkTouched && !scope->set();]=])
index_block(Changes_TrackLinks [=[    // Not here: walking or pruning them changes what is watched (ensureWatcher),]=] [=[    if (!wakeForLinks && !wakeForPrune)]=])
index_block(Changes_NeedLinkPass [=[    if (!wakeForLinks && !wakeForPrune)]=] [=[    ::SetEvent(m_linksWake.get());
    QMetaObject::invokeMethod(this, [this] { walkOwedFolders(); }, Qt::QueuedConnection);]=])
index_block(Changes_TakeLinksMade [=[    QMetaObject::invokeMethod(this, [this] { walkOwedFolders(); }, Qt::QueuedConnection);
}

void IndexService::takeLinksMade(std::stop_token stop)]=] [=[    if (prune && !scope()->set())]=])
index_block(Changes_PruneGone [=[        pruneGoneAutoLinks();]=] [=[    if (!links.empty() && !scope()->set())
        takeLinks(stop, {}, links, true);
    if (!verify.empty() && !stop.stop_requested()) {]=])
index_block(Changes_Recheck [=[        takeLinks(stop, {}, links, true);
    if (!verify.empty() && !stop.stop_requested()) {]=] [=[            scheduleDisplayNameRefresh(false);
            if (!nested.empty() && !curScope->set())]=])
index_block(Save_WriteSnapshot [=[        return Save::Skipped; // never persist a half-built index]=] [=[    m_mover = std::jthread([this, to = QDir::cleanPath(QDir::fromNativeSeparators(folder))](std::stop_token stop) {]=])
index_block(Save_MoveFiles [=[        const std::error_code error = moveFiles(to, stop);]=] [=[    if (QString::compare(from, to, Qt::CaseInsensitive) == 0)]=])
index_block(Save_SameLocation [=[        return {};

    int reported = -1;]=] [=[    int reported = -1;]=])
index_block(Save_CopyIndex [=[    int reported = -1;]=] [=[        error = systemError(ERROR_WRITE_FAULT);]=])
index_block(Save_CancelMove [=[    else if (stop.stop_requested())]=] [=[        error = systemError(ERROR_FILE_CORRUPT);]=])
index_block(Save_CommitMove [=[    if (error) {]=] [=[    m_folder = to;]=])
index_block(Save_SetLocation [=[    m_folder = to;]=] [=[#else
#include "index/Save.inc"]=])
index_block(Maintenance_PeriodicSave [=[void IndexService::saveInBackground()]=] [=[    const auto& roots = index->roots();]=])
index_block(Maintenance_MarkUnsure [=[    m_content->markUnsure([&](EntryId e) {]=] [=[        while (index->scan(e).parent != kNoEntry)]=])
