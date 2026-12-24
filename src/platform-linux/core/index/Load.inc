        const auto path = indexfolder::snapshotPath(m_folder);
        QFile baseline(path);
        const auto readable = posix::openForLoad(baseline);
        m_local->unreadableSnapshot = readable == posix::Read::Unknown;
        auto contents = readable == posix::Read::Opened && posix::owned(baseline.handle()) ? snapshot::load(path) : std::nullopt;
        if (contents && contents->rules == crawler->rules()) {
#include "index/shared/Load_MatchVolumes.inc"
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
