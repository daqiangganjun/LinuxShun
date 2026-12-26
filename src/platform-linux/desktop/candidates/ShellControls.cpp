#include "../none/Stubs.h"

namespace ws::desktop {
// 第 9 步登记 kde。从专用到通用排列。
std::vector<Candidate<ShellControls>> ShellControls::candidates() { return {}; }
std::unique_ptr<ShellControls> ShellControls::none(Support why) { return std::make_unique<none::ShellControls>(std::move(why)); }
}
