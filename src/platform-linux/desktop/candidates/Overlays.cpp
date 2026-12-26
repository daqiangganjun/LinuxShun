#include "../none/Stubs.h"

namespace ws::desktop {
// 第 6 步登记 layer 与 xdg。从专用到通用排列。
std::vector<Candidate<Overlays>> Overlays::candidates() { return {}; }
std::unique_ptr<Overlays> Overlays::none(Support why) { return std::make_unique<none::Overlays>(std::move(why)); }
}
