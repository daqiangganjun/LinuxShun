#include "index/shared/LocalPass_Sync.inc"
    if (!stop.stop_requested()) takeLinksMade(stop);
    if (!stop.stop_requested()) compactIfWasteful();
}
