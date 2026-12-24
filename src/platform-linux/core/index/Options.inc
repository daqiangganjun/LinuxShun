    if (m_stopped || state() != State::Idle || m_running) return;
    setProperty("available", true);
    if (m_options.initialIndex) { setState(State::Ready); return; }
#include "index/shared/Options_Start.inc"
#include "index/shared/Options_Timers.inc"
#include "index/shared/Options_Rebuild.inc"
#include "index/shared/Options_SetOptions.inc"
    {
        std::lock_guard guard(m_filesMutex);
        localOptions(options, m_folder);
    }
#include "index/shared/Options_Content.inc"
#include "index/shared/Options_Pause.inc"
#include "index/shared/Options_Idle.inc"
#include "index/shared/Options_Shares.inc"
        unsupported("ShareIndexer::setOptions");
#include "index/shared/Options_RuleChanges.inc"
    std::unique_lock files(m_filesMutex);
    m_local->stable = false;
#include "index/shared/Options_UpdateRules.inc"
    m_crawler.store(m_local->scanner(m_options.rules));
#include "index/shared/Options_ReplaceScope.inc"
    files.unlock();
#include "index/shared/Options_StartPass.inc"
    if (!folders) folders = std::vector{QDir::homePath().toStdWString()};
#include "index/shared/Options_StopWorker.inc"
    std::unique_lock files(m_filesMutex);
    m_local->stable = false;
#include "index/shared/Options_SetScope.inc"
    files.unlock();
