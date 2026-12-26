#include "../kde/KeyState.h"
#include "../none/Stubs.h"

namespace ws::desktop {
std::vector<Candidate<ModifierKeys>> ModifierKeys::candidates() { return {{"kde", [] { return kde::makeModifierKeys(); }}}; }
std::unique_ptr<ModifierKeys> ModifierKeys::none(Support why) { return std::make_unique<none::ModifierKeys>(std::move(why)); }
}
