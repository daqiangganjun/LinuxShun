#include "../kde/KWinPointer.h"
#include "../none/Stubs.h"

namespace ws::desktop {
std::vector<Candidate<Pointer>> Pointer::candidates() { return {{"kde", [] { return kde::makePointer(); }}}; }
std::unique_ptr<Pointer> Pointer::none(Support why) { return std::make_unique<none::Pointer>(std::move(why)); }
}
