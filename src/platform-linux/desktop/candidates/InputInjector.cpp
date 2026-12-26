#include "../none/Stubs.h"

namespace ws::desktop {
// 第 8 步登记 portal。从专用到通用排列。
std::vector<Candidate<InputInjector>> InputInjector::candidates() { return {}; }
std::unique_ptr<InputInjector> InputInjector::none(Support why) { return std::make_unique<none::InputInjector>(std::move(why)); }
}
