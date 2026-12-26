#include "../none/Stubs.h"

namespace ws::desktop {
// 第 7 步登记 kde；第 11 步 portal。从专用到通用排列。
std::vector<Candidate<ScreenGrab>> ScreenGrab::candidates() { return {}; }
std::unique_ptr<ScreenGrab> ScreenGrab::none(Support why) { return std::make_unique<none::ScreenGrab>(std::move(why)); }
}
