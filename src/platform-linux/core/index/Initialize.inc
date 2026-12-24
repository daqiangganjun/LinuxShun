#include "index/shared/Initialize_LinkWatchTable.inc"
static void localOptions(IndexService::Options& options, const QString& folder)
{
    if (!options.folders)
        options.folders = options.selectedDrives.value_or(std::vector{QDir::homePath().toStdWString()});
    for (const auto& path : options.extraFolders)
        if (!contains(*options.folders, path)) options.folders->push_back(path);
    if (!folder.isEmpty() && !contains(options.rules.excludedPaths, folder.toStdWString()))
        options.rules.excludedPaths.push_back(folder.toStdWString());
    for (const auto& f : options.hidden.excludedPaths)
        if (!contains(options.content.hidden.excludedPaths, f)) options.content.hidden.excludedPaths.push_back(f);
    for (const auto& f : options.hidden.excludedNames)
        if (!contains(options.content.hidden.excludedNames, f)) options.content.hidden.excludedNames.push_back(f);
}
#include "index/shared/Initialize_Constructor.inc"
    m_local = std::make_unique<Local>();
    setProperty("available", false);
    setProperty("sharesAvailable", false);
    m_access.store(std::make_shared<ntfs::NoVolumeAccess>());
    m_folder = folder.isEmpty() ? QString{} : posix::dataPath(m_folder);
    if (!m_folder.isEmpty()) m_local->lock.fd = posix::storage(m_folder);
    if (m_local->lock.fd < 0) {
        if (!folder.isEmpty()) {
            setProperty("storageError", true);
            qWarning("Index storage unavailable (errno %d), using temporary storage", errno);
        }
        m_local->scratch = std::make_unique<QTemporaryDir>();
        if (!m_local->scratch->isValid()) throw std::runtime_error("No private index directory");
        m_folder = m_local->scratch->path();
    }
    localOptions(m_options, m_folder);
#include "index/shared/Initialize_Hidden.inc"
    m_crawler.store(m_local->scanner(m_options.rules));
#include "index/shared/Initialize_Scope.inc"
    m_index.store(m_options.initialIndex ? m_options.initialIndex : std::make_shared<FileIndex>());
    m_local->attach(*index());
#include "index/shared/Initialize_Content.inc"
    m_shares = std::make_unique<ShareIndexer>(ShareIndexer::Source{}, m_options.shares, ShareIndexer::Callbacks{});
    m_shareContent = std::make_unique<remotecontent::Indexer>(remotecontent::Indexer::Source{}, remotecontent::Indexer::Callbacks{});
