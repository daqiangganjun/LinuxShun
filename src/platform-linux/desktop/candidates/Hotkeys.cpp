#include "../none/Stubs.h"

namespace ws::desktop {
// 第 4 步登记 kde；第 11 步 portal，第 12 步 x11。从专用到通用排列。
std::vector<Candidate<Hotkeys>> Hotkeys::candidates() { return {}; }
std::unique_ptr<Hotkeys> Hotkeys::none(Support why) { return std::make_unique<none::Hotkeys>(std::move(why)); }
}
