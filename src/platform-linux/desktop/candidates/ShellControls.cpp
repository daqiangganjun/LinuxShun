#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<ShellControls> makePlasmaShell();
// 从专用到通用排列。
std::vector<Candidate<ShellControls>> ShellControls::candidates() { return {{"kde", [] { return makePlasmaShell(); }}}; }
std::unique_ptr<ShellControls> ShellControls::none(Support why) { return std::make_unique<none::ShellControls>(std::move(why)); }
}
