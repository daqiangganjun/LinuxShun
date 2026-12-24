#include "index/shared/Maintenance_PeriodicSave.inc"
    const EntryId volume = index->findPath(root);
    if (volume == kNoEntry) return;
#include "index/shared/Maintenance_MarkUnsure.inc"
        for (; e != kNoEntry; e = index->scan(e).parent)
            if (e == volume) return true;
        return false;
