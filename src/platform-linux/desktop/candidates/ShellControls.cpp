#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<ShellControls> makePlasmaShell();
std::unique_ptr<ShellControls> makeGnomeShell();
// 从专用到通用排列。
std::vector<Candidate<ShellControls>> ShellControls::candidates() { return {{"gnome", [] { return makeGnomeShell(); }}, {"kde", [] { return makePlasmaShell(); }}}; }
std::unique_ptr<ShellControls> ShellControls::none(Support why) { return std::make_unique<none::ShellControls>(std::move(why)); }
}
