#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<ClipboardControl> makeExtClipboard();
std::unique_ptr<ClipboardControl> makeWlrClipboard();
std::vector<Candidate<ClipboardControl>> ClipboardControl::candidates()
{
    return {{"ext", [] { return makeExtClipboard(); }}, {"wlr", [] { return makeWlrClipboard(); }}};
}
std::unique_ptr<ClipboardControl> ClipboardControl::none(Support why) { return std::make_unique<none::ClipboardControl>(std::move(why)); }
}
