#include "AppCatalog.h"
#include "IndexService.h"
#include "SearchSource.h"
#include "SystemCatalog.h"
#include "Unsupported.h"

namespace ws {
AppCatalog::AppCatalog(QObject* parent)
    : QObject(parent), m_apps(std::make_shared<AppList>()), m_programs(m_apps)
{
    setProperty("available", false);
    unsupported("AppCatalog::AppCatalog");
}
AppCatalog::~AppCatalog() = default;
std::shared_ptr<const AppList> AppCatalog::apps() const { std::lock_guard lock(m_mutex); return m_apps; }
std::shared_ptr<const AppList> AppCatalog::programs() const { std::lock_guard lock(m_mutex); return m_programs; }
bool AppCatalog::isLoaded() const { std::lock_guard lock(m_mutex); return bool(m_all); }
void AppCatalog::setApps(std::shared_ptr<const AppList> list)
{
    if (!list)
        return;
    { std::lock_guard lock(m_mutex); m_apps = m_all = std::move(list); }
    setProperty("available", true);
    emit changed();
}
void AppCatalog::setPrograms(std::shared_ptr<const AppList> list)
{
    if (list) {
        std::lock_guard lock(m_mutex);
        m_programs = std::move(list);
    }
}
void AppCatalog::refresh(bool) { unsupported("AppCatalog::refresh"); }
void AppCatalog::checkPrograms() { unsupported("AppCatalog::checkPrograms"); }

SystemCatalog::SystemCatalog(QObject* parent) : QObject(parent), m_places(std::make_shared<PlaceList>())
{
    setProperty("available", false);
    unsupported("SystemCatalog::SystemCatalog");
}
SystemCatalog::~SystemCatalog() = default;
std::shared_ptr<const PlaceList> SystemCatalog::places() const { std::lock_guard lock(m_mutex); return m_places; }
void SystemCatalog::setPlaces(std::shared_ptr<const PlaceList> list)
{
    if (!list)
        return;
    { std::lock_guard lock(m_mutex); m_read = m_places = std::move(list); }
    setProperty("available", true);
    emit changed();
}
void SystemCatalog::refresh(bool) { unsupported("SystemCatalog::refresh"); }

int ContentIndexer::documentProcessLimit() noexcept { return std::clamp(int(std::thread::hardware_concurrency()) / 4, 2, 8); }
std::uint64_t ContentIndexer::largeDocumentBytes() noexcept { return 16ull << 20; }
struct ShareIndexer::Share {};
struct remotecontent::Indexer::Share {};
ChangeWatcher::~ChangeWatcher() = default;
ShareIndexer::ShareIndexer(Source source, Options options, Callbacks callbacks)
    : m_source(std::move(source)), m_callbacks(std::move(callbacks)), m_options(std::move(options))
{
    unsupported("ShareIndexer::ShareIndexer");
}
ShareIndexer::~ShareIndexer() = default;
remotecontent::Indexer::Indexer(Source source, Callbacks callbacks, Times times)
    : m_source(std::move(source)), m_callbacks(std::move(callbacks)), m_times(times)
{
    unsupported("remotecontent::Indexer::Indexer");
}
remotecontent::Indexer::~Indexer() = default;
ContentIndexer::ContentIndexer(std::shared_ptr<ContentIndex> content, Source source, Options options, Timing timing)
    : m_content(std::move(content)), m_source(std::move(source)), m_timing(timing), m_options(std::move(options))
{
    unsupported("ContentIndexer::ContentIndexer");
}
ContentIndexer::~ContentIndexer() = default;
void ContentIndexer::setSearchBoxOpen(bool open) noexcept { m_searchBoxOpen.store(open); }

IndexService::IndexService(QString folder, Options options, QObject* parent)
    : QObject(parent), m_options(std::move(options)), m_folder(std::move(folder))
{
    setProperty("available", false);
    setProperty("sharesAvailable", false);
    m_index.store(m_options.initialIndex ? m_options.initialIndex : std::make_shared<FileIndex>());
    m_contentIndexer = std::make_unique<ContentIndexer>(nullptr, ContentIndexer::Source{}, m_options.content);
    m_shares = std::make_unique<ShareIndexer>(ShareIndexer::Source{}, ShareIndexer::Options{}, ShareIndexer::Callbacks{});
    m_shareContent = std::make_unique<remotecontent::Indexer>(remotecontent::Indexer::Source{}, remotecontent::Indexer::Callbacks{});
    unsupported("IndexService::IndexService");
}
IndexService::~IndexService() = default;
void IndexService::start()
{
    if (!m_options.initialIndex) {
        unsupported("IndexService::start");
        return;
    }
    m_state.store(State::Ready);
    setProperty("available", true);
    emit stateChanged();
}
std::size_t IndexService::itemCount() const
{
    auto snapshot = index();
    return snapshot->liveCount();
}
std::vector<IndexService::Reading> IndexService::readingVolumes() const
{
    unsupported("IndexService::readingVolumes");
    return {};
}

quint64 SearchEngine::submit(Request request)
{
    const auto id = ++m_latest;
    QMetaObject::invokeMethod(this, [this, id, request = std::move(request)] {
        if (isStale(id))
            return;
        auto* source = dynamic_cast<SearchSource*>(this);
        if (!source)
            unsupported("SearchEngine::submit");
        setProperty("lastError", source ? QString() : QStringLiteral("not implemented on Linux: SearchEngine::submit"));
        const auto rows = source ? source->find(request) : SearchResults{};
        if (request.scope == Scope::Content) {
            emit resultsReady(id, {}, source ? 0 : -1, 0);
            if (!isStale(id)) emit contentResults(id, rows);
            if (!isStale(id)) emit contentProgress(id, 0, 0, true);
        } else {
            emit resultsReady(id, rows, source ? rows.size() : -1, 0);
        }
    }, Qt::QueuedConnection);
    return id;
}
void SearchEngine::cancel() { ++m_latest; }
} // namespace ws
