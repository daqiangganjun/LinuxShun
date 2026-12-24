void IndexService::openLinuxStorage(const QString& folder)
{
#include "IndexStorage.inc"
}

bool IndexService::watchLimitReached() const
{
    return watchLimits::reached(m_watcher.load().get());
}

void IndexService::startWithRoots(Options options)
{
    if (!m_options.deferStorage || m_stopped) return;
    const auto original = m_folder;
    openLinuxStorage(original);
    if (m_folder != original) m_content->relocate(indexfolder::contentPath(m_folder));
    localOptions(options, m_folder);
    m_options = std::move(options);
    m_hidden.store(hiddenOf(m_options.hidden));
    m_crawler.store(m_local->scanner(m_options.rules));
#include "index/shared/Initialize_Scope.inc"
    start();
}
