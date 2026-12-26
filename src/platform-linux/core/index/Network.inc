// 已挂载的网络目录（cifs、nfs、sshfs 等）。断开后挂载点看起来是空目录，服务器无响应时会卡在内核里，
// 因此每一遍开始前先在限时的线程里确认，确认不了的停用，条目保留。
namespace {
constexpr auto kNetworkProbe = 4s;
constexpr auto kEmptyBelieved = 30min; // 有内容的目录突然变空，多久后才相信。与上游对共享的处理相同
constexpr auto kNetworkRetryFirst = 1min, kNetworkRetryLast = 5min;

enum class FolderLook { Filled, Empty, Gone, Silent };
FolderLook lookAt(const std::wstring& disk, std::stop_token stop)
{
    return posix::bounded([disk]() -> FolderLook {
        const int fd = posix::openPath(posix::native(disk), O_DIRECTORY | O_RDONLY);
        if (fd < 0) return errno == ENOENT || errno == ENOTDIR ? FolderLook::Gone : errno == EACCES || errno == EPERM ? FolderLook::Filled : FolderLook::Silent;
        DIR* const dir = ::fdopendir(fd);
        if (!dir) { ::close(fd); return FolderLook::Silent; }
        auto look = FolderLook::Empty;
        for (;;) {
            errno = 0;
            const dirent* const entry = ::readdir(dir);
            if (!entry) { if (errno) look = FolderLook::Silent; break; }
            if (std::string_view(entry->d_name) != "." && std::string_view(entry->d_name) != "..") { look = FolderLook::Filled; break; }
        }
        ::closedir(dir);
        return look;
    }, [stop] { return stop.stop_requested(); }, kNetworkProbe, posix::ioLane(disk)).value_or(FolderLook::Silent);
}
}

// 返回重新可用、需要重新核对的目录。
std::vector<std::wstring> IndexService::checkNetworkFolders(const Scope& scope, const FileIndex* index, std::stop_token stop)
{
    using Why = NetworkFolders::Why;
    auto& network = m_local->network;
    std::set<std::wstring> before;
    std::map<std::wstring, NetworkFolders::Away> awayBefore;
    {
        std::lock_guard lock(network.mutex);
        before = network.roots;
        awayBefore = network.away;
    }
    std::set<std::wstring> roots;
    std::map<std::wstring, NetworkFolders::Away> away;
    std::vector<std::wstring> back, places, awayPlaces;
    std::set<std::wstring> filledMounts;
    for (const auto& root : scope.all()) {
        if (stop.stop_requested()) return {};
        const auto disk = m_local->tree->real(root);
        const auto mount = mounted::of(disk);
        const bool here = mount && mount->network;
        bool filled = false, remote = false;
        if (index) {
            const auto lock = index->readLock();
            const auto id = index->findPath(root);
            const auto child = id == kNoEntry ? kNoEntry : index->entry(id).firstChild();
            filled = child != kNoEntry;
            remote = filled && (index->scan(child).flags & EntryFlag::Remote);
        }
        if (!here && !remote && !before.contains(root)) continue;
        roots.insert(root);
        places.push_back(root);
        if (disk != root) places.push_back(disk);
        std::optional<Why> why;
        bool seen = false;
        const auto known = awayBefore.find(root);
        if (!here) why = Why::Unmounted;
        else if (const auto look = lookAt(disk, stop); stop.stop_requested()) return {};
        else if (seen = look == FolderLook::Filled; look == FolderLook::Silent) why = Why::Silent;
        else if (look != FolderLook::Filled && filled
            && (known == awayBefore.end() || known->second.why != Why::Empty
                || std::chrono::steady_clock::now() - known->second.since < kEmptyBelieved))
            why = Why::Empty;
        if (!why) {
            if (seen && filled) filledMounts.insert(root);
            if (known != awayBefore.end()) back.push_back(root);
            continue;
        }
        const bool same = known != awayBefore.end() && known->second.why == *why;
        if (!same) qInfo("Network folder is away (%s)", *why == Why::Unmounted ? "not mounted" : *why == Why::Silent ? "no answer" : "suddenly empty");
        away[root] = {*why, same ? known->second.since : std::chrono::steady_clock::now()};
        awayPlaces.push_back(root);
        if (disk != root) awayPlaces.push_back(disk);
    }
    const bool changed = roots != before || !std::ranges::equal(away, awayBefore, {}, [](const auto& a) { return a.first; }, [](const auto& a) { return a.first; });
    {
        std::lock_guard lock(network.mutex);
        network.roots = std::move(roots);
        network.away = std::move(away);
    }
    {
        std::unique_lock lock(m_local->tree->mutex);
        m_local->tree->filledMounts = std::move(filledMounts);
        m_local->tree->mountEmptied = [this] { QMetaObject::invokeMethod(this, [this] { refreshVolumes(); }, Qt::QueuedConnection); };
    }
    mounted::setRoots(std::move(places));
    mounted::setAway(std::move(awayPlaces));
    if (changed) {
        noteFoldersChanged();
        QMetaObject::invokeMethod(this, [this] { emit sharesChanged(); }, Qt::QueuedConnection); // 搜索结果的离线标记
    }
    return back;
}

// 网络目录的条目带 Remote 标记，与上游的共享一样不读取内容。停用的不核对。
void IndexService::markNetworkFolders(FileIndex& index, std::vector<std::wstring>& folders)
{
    std::set<std::wstring> roots, away;
    {
        std::lock_guard lock(m_local->network.mutex);
        roots = m_local->network.roots;
        for (const auto& [root, a] : m_local->network.away) away.insert(root);
    }
    std::vector<std::pair<std::wstring, FolderStatus::State>> states;
    std::erase_if(folders, [&](const auto& f) {
        if (!away.contains(f)) return false;
        states.push_back({f, FolderStatus::State::Offline});
        return true;
    });
    setFolderStates(states);
    for (const auto& root : roots) {
        if (away.contains(root)) continue;
        const auto lock = index.writeLock();
        const auto id = index.findPath(root);
        if (id != kNoEntry && !(index.scan(id).flags & EntryFlag::Remote))
            index.setFlags(id, static_cast<std::uint8_t>(index.scan(id).flags | EntryFlag::Remote));
    }
}

// 卸载和重新挂载由挂载表通知。挂载还在而服务器没有应答时，隔一阵再试。
void IndexService::scheduleNetworkRetry()
{
    auto& network = m_local->network;
    std::chrono::milliseconds delay {0};
    {
        std::lock_guard lock(network.mutex);
        const bool waiting = std::ranges::any_of(network.away, [](const auto& a) { return a.second.why != NetworkFolders::Why::Unmounted; });
        const bool stuck = std::ranges::any_of(network.roots, [&](const auto& r) { return !network.away.contains(r) && posix::ioStuck(m_local->tree->real(r)); });
        if (stuck) delay = 1s; // 核对途中失去响应：马上再确认一次，标为离线
        else if (!waiting) network.retry = {};
        else delay = network.retry = std::clamp<std::chrono::milliseconds>(network.retry * 2, kNetworkRetryFirst, kNetworkRetryLast);
    }
    if (delay.count() == 0) return;
    QMetaObject::invokeMethod(this, [this, delay] {
        const auto generation = ++m_networkRetry;
        QTimer::singleShot(delay, this, [this, generation] {
            if (generation == m_networkRetry) refreshVolumes();
        });
    }, Qt::QueuedConnection);
}

