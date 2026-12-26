#pragma once
#include <cstdint>

struct wl_registry;
struct org_kde_kwin_keystate;

namespace ws {
// 剪贴板连接上的修饰键状态。对外查询见 paste::modifiersDown、heldClipboardKeys、clipboardGesture。
void bindHeldKeys(org_kde_kwin_keystate*& keys, wl_registry* registry, uint32_t id, const char* name, uint32_t version);
void releaseHeldKeys(org_kde_kwin_keystate* keys);
}
