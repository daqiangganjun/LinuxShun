#include "SaveDue.h"
#include "Unc.h"
#include "IndexService.h"
#include "IndexFolder.h"
#include "SearchEngine.h"
#include "Snapshot.h"

namespace ws {
namespace {
// 强制保留未由预览程序调用、实际主程序使用的接口引用。
template<auto Method> struct Symbol {
    static inline auto volatile value = Method;
};
template<auto... Methods> bool linked() { return ((Symbol<Methods>::value != nullptr) && ...); }
}
bool applicationIndexApi()
{
    return linked<
        &IndexService::start, &IndexService::shutdown, &IndexService::rebuild, &IndexService::setOptions,
        &IndexService::setScope, static_cast<bool (IndexService::*)() const>(&IndexService::foldersOnly), &IndexService::folderStatuses, &IndexService::verifyFolder,
        &IndexService::setVolumeAccess, &IndexService::moveTo, &IndexService::moving, &IndexService::prewarmSoon,
        &IndexService::suspendVolume, &IndexService::resumeVolume, &IndexService::refreshVolumes,
        &IndexService::recheckUnreadyVolumes, &IndexService::unreadyVolumes, &IndexService::volumeRoots,
        &IndexService::heldVolumeRoots, &IndexService::index, &IndexService::contentIndex, &IndexService::hiddenFolders,
        &IndexService::readingContent, &IndexService::contentDisks, &IndexService::contentIndexer, &IndexService::state,
        &IndexService::volumeAccessKind, &IndexService::volumeAccess, &IndexService::shares, &IndexService::shareContent,
        &IndexService::isRefreshing, &IndexService::saving, &IndexService::itemCount, &IndexService::readingVolumes,
        &IndexService::saveSnapshot, &IndexService::unsaved,
        &indexfolder::snapshotPath, &indexfolder::scopePath, &indexfolder::contentPath, &indexfolder::size,
        &indexfolder::hasIndex, &indexfolder::onlyIndexFiles, &indexfolder::onExternalDisk, &indexfolder::onSpinningDisk,
        &indexfolder::readIntoCache, &indexfolder::copy, &indexfolder::remove, &snapshot::save, &snapshot::load,
        &SearchEngine::submit, &SearchEngine::cancel, &ContentIndexer::wake, &ContentIndexer::status,
        &ContentIndexer::pause, &ContentIndexer::resume, &ContentIndexer::setOptions, &ContentIndexer::setSearchBoxOpen,
        &ContentIndexer::setUserPaused, &ContentIndexer::setIdleOnly, &ContentIndexer::diagnosticStatus,
        &ChangeWatcher::setTell, &ChangeWatcher::setRoots, &ChangeWatcher::roots, &ChangeWatcher::bufferBytes,
        &ChangeWatcher::bufferAfter, &applyChanges, &ws::probePath, &directoryLinkTarget, &hasDirectoryLink,
        &listLocalVolumes, &readingGroups, &volumeReadyNow, &isExternalVolume, &placementOf,
        &DocExtractor::extractFile, &DocExtractor::extractTableFile, &DocExtractor::renderFile, &DocExtractor::listArchive>();
}
}
