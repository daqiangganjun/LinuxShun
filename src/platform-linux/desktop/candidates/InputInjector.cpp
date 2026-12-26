#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<InputInjector> makePortalInput();
std::vector<Candidate<InputInjector>> InputInjector::candidates()
{
    return {{"portal", [] { return makePortalInput(); }}};
}
std::unique_ptr<InputInjector> InputInjector::none(Support why) { return std::make_unique<none::InputInjector>(std::move(why)); }
}
