    for (const std::size_t i : which) {
        if (const auto& chosen = scope->on(volumes[i].root);
#include "index/shared/Walk_SelectFolders.inc"
#include "index/shared/Walk_BeginWalk.inc"
        completed = walkFolders(stop, *index, *crawler, std::move(folders), firstBuild, &links);
#include "index/shared/Walk_WalkVolumes.inc"
    if (completed) {
        for (auto i : which) linksRead.push_back(volumes[i].root);
        takeLinks(stop, linksRead, links, true);
    }
#include "index/shared/Walk_ReplayJournal.inc"
#include "index/shared/Walk_CheckComplete.inc"
    if (!linksMade.empty())
#include "index/shared/Walk_Compact.inc"
#include "index/shared/Walk_Ready.inc"
#include "index/shared/Walk_EndSync.inc"
