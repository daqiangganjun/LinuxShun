#include "../kde/ScreenShot2.h"
#include "../none/Stubs.h"
#include "../portal/Portals.h"

namespace ws::desktop {
// 从专用到通用排列。
std::vector<Candidate<ScreenGrab>> ScreenGrab::candidates() { return {{"kde", [] { return kde::makeScreenGrab(); }}, {"portal", [] { return portal::makeScreenGrab(); }}}; }
std::unique_ptr<ScreenGrab> ScreenGrab::none(Support why) { return std::make_unique<none::ScreenGrab>(std::move(why)); }
}
