#include "../kde/PlasmaWindows.h"
#include "../none/Stubs.h"

namespace ws::desktop {
// 第 12、13 步 x11、wlr。从专用到通用排列。
std::vector<Candidate<WindowList>> WindowList::candidates() { return {{"kde", [] { return kde::makeWindowList(); }}}; }
std::unique_ptr<WindowList> WindowList::none(Support why) { return std::make_unique<none::WindowList>(std::move(why)); }
}
