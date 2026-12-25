        const auto path = indexfolder::snapshotPath(m_folder);
        QFile baseline(path);
        const auto readable = posix::openForLoad(baseline);
        m_local->unreadableSnapshot = readable == posix::Read::Unknown;
        auto contents = readable == posix::Read::Opened && posix::owned(baseline.handle()) ? snapshot::load(path) : std::nullopt;
        if (contents && contents->rules == crawler->rules()) {
#include "index/shared/Load_MatchVolumes.inc"
            // 上次保存时在网络上的目录：条目都带 Remote 标记，现在没有挂载也不能当成空目录。
            if (!checkNetworkFolders(*scope, contents->index.get(), stop).empty() || !m_local->network.away.empty()) {
                std::lock_guard lock(m_local->network.mutex);
                for (const auto& [root, away] : m_local->network.away)
                    if (!contains(suspended, root)) suspended.push_back(root);
            }
#include "index/shared/Load_RestoreContent.inc"
            m_local->attach(loaded);
            m_content->markUnsure([](EntryId) { return true; });
#include "index/shared/Load_PublishSnapshot.inc"
            const auto published = std::make_shared<std::promise<void>>();
            auto visible = published->get_future();
            QMetaObject::invokeMethod(this, [this, published] {
                QMetaObject::invokeMethod(this, [published] { published->set_value(); }, Qt::QueuedConnection);
            }, Qt::QueuedConnection);
            visible.wait_for(150ms);
#include "index/shared/Load_RestoreScope.inc"
            m_autoLinks.clear();
#include "index/shared/Load_KnownVolumes.inc"
