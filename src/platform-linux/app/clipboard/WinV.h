#pragma once
#include <functional>

namespace ws {
struct Desktop;
namespace winv {
bool reconcile(Desktop&, bool enabled, std::function<void()> trigger);
void detach(Desktop& desktop);
bool giveBack(Desktop* desktop);
}
}
