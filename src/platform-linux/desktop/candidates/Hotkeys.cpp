#include "../none/Stubs.h"
#include "../portal/Portals.h"
#include "../kde/KGlobalAccelBus.h"

namespace ws::desktop {
// 从专用到通用排列。
std::vector<Candidate<Hotkeys>> Hotkeys::candidates() { return {{"kde", [] { return makeKGlobalAccel(); }}, {"portal", [] { return portal::makeHotkeys(); }}}; }
std::unique_ptr<Hotkeys> Hotkeys::none(Support why) { return std::make_unique<none::Hotkeys>(std::move(why)); }
}
