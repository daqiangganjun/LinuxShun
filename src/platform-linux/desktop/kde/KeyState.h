#pragma once
// org_kde_kwin_keystate：绑定帮助与 ModifierKeys 实现。
#include "../ModifierKeys.h"
#include "app/keystate.h"

#include <cstdint>

struct wl_registry;

namespace ws::desktop::kde {
// 在调用方自己的连接上绑定，事件顺序与该连接上的其他事件一致。全局对象不是 keystate v5 时返回空。
org_kde_kwin_keystate* bindKeyState(wl_registry* registry, uint32_t id, const char* name, uint32_t version,
                                    const org_kde_kwin_keystate_listener& listener, void* data);
std::unique_ptr<desktop::ModifierKeys> makeModifierKeys();
}
