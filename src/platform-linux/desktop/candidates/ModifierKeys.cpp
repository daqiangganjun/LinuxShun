#include "../none/Stubs.h"

namespace ws::desktop {
// 第 5 步登记 kde。从专用到通用排列。
std::vector<Candidate<ModifierKeys>> ModifierKeys::candidates() { return {}; }
std::unique_ptr<ModifierKeys> ModifierKeys::none(Support why) { return std::make_unique<none::ModifierKeys>(std::move(why)); }
}
