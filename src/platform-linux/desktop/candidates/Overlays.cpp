#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<Overlays> makeLayerOverlays();
std::unique_ptr<Overlays> makeXdgOverlays();
std::unique_ptr<Overlays> makeDisabledOverlays(Support why);
std::vector<Candidate<Overlays>> Overlays::candidates()
{
    return {{"layer", [] { return makeLayerOverlays(); }}, {"xdg", [] { return makeXdgOverlays(); }}};
}
std::unique_ptr<Overlays> Overlays::none(Support why) { return makeDisabledOverlays(std::move(why)); }
}
