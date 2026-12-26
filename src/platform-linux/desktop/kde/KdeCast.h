#pragma once
// zkde_screencast_unstable_v1 区域与窗口投放。
#include "../ScreenCast.h"

namespace ws::desktop::kde {
std::unique_ptr<desktop::ScreenCast> makeScreenCast();
}
