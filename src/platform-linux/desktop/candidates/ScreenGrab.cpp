#include "../kde/ScreenShot2.h"
#include "../none/Stubs.h"

namespace ws::desktop {
// 第 11 步 portal。从专用到通用排列。
std::vector<Candidate<ScreenGrab>> ScreenGrab::candidates() { return {{"kde", [] { return kde::makeScreenGrab(); }}}; }
std::unique_ptr<ScreenGrab> ScreenGrab::none(Support why) { return std::make_unique<none::ScreenGrab>(std::move(why)); }
}
