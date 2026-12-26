#include "../none/Stubs.h"

namespace ws::desktop {
// 第 8 步登记 data-control。从专用到通用排列。
std::vector<Candidate<ClipboardControl>> ClipboardControl::candidates() { return {}; }
std::unique_ptr<ClipboardControl> ClipboardControl::none(Support why) { return std::make_unique<none::ClipboardControl>(std::move(why)); }
}
