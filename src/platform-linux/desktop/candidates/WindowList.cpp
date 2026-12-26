#include "../none/Stubs.h"

namespace ws::desktop {
// 第 5 步登记 kde；第 12、13 步 x11、wlr。从专用到通用排列。
std::vector<Candidate<WindowList>> WindowList::candidates() { return {}; }
std::unique_ptr<WindowList> WindowList::none(Support why) { return std::make_unique<none::WindowList>(std::move(why)); }
}
