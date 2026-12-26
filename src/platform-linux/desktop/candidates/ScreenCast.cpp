#include "../kde/KdeCast.h"
#include "../none/Stubs.h"
#include "../portal/Portals.h"

namespace ws::desktop {
// 从专用到通用排列。
std::vector<Candidate<ScreenCast>> ScreenCast::candidates() { return {{"kde", [] { return kde::makeScreenCast(); }}, {"portal", [] { return portal::makeScreenCast(); }}}; }
std::unique_ptr<ScreenCast> ScreenCast::none(Support why) { return std::make_unique<none::ScreenCast>(std::move(why)); }
}
