    if (parent == kNoEntry || name.empty() || index->childForUpdate(parent, utf8, true) != kNoEntry)
#include "index/shared/Prepare_RuleWalk.inc"
            const auto disk = m_local->tree->real(path);
            c.excluded = crawler.isExcludedPath(path) || crawler.isExcludedPath(disk) || posix::forbidden(disk);
#include "index/shared/Prepare_CheckExcluded.inc"
                c.presence = presenceOf(disk);
#include "index/shared/Prepare_PlanScope.inc"
                if (c.excluded || c.presence == Presence::Missing) {
                    if (const auto id = index->findPath(c.path); id != kNoEntry)
                        removed += index->remove(id);
                    states.push_back({c.path, c.excluded ? State::Excluded : State::NotFound});
                    continue;
                }
                if (c.presence == Presence::Folder) {
                    if (!c.vouched || !contains(m_scopedVolumes, root)) added.push_back(c.path);
                    if (!contains(m_placed, c.path)) m_placed.push_back(c.path);
                    keep.push_back(rootId);
                    continue;
                }
#include "index/shared/Prepare_KeepOnFailure.inc"
#include "index/shared/Prepare_EndRoot.inc"
