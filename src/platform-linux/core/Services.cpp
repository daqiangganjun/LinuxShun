#include "AppCatalog.h"
#include "IndexService.h"
#include "Unc.h"
#include "Wtf8.h"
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

struct ShareIndexer::Share {};
struct remotecontent::Indexer::Share {};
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
std::vector<std::wstring> ShareIndexer::offlineRoots() const
{
    if (!m_options.shares.empty()) unsupported("ShareIndexer::offlineRoots");
    return {};
}
std::vector<remotecontent::Indexer::Status> remotecontent::Indexer::statuses() const
{
    unsupported("remotecontent::Indexer::statuses");
    return {};
}
namespace remotecontent {
#include "remoteStamp.inc"
}

namespace {
std::string toUtf8(std::wstring_view s) { return wtf8::fromUtf16(wtf8::view(s)); }
std::wstring wideName(const FileIndex& index, EntryId id) { return wtf8::toQString(index.name(id)).toStdWString(); }
}
#include "shareRoot.inc"
}
