#include "../kde/KdeCast.h"
#include "../none/Stubs.h"

namespace ws::desktop {
// 第 11 步 portal。从专用到通用排列。
std::vector<Candidate<ScreenCast>> ScreenCast::candidates() { return {{"kde", [] { return kde::makeScreenCast(); }}}; }
std::unique_ptr<ScreenCast> ScreenCast::none(Support why) { return std::make_unique<none::ScreenCast>(std::move(why)); }
}
