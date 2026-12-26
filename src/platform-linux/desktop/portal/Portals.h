#pragma once
// 门户后端的工厂。
#include "../Hotkeys.h"
#include "../ScreenCast.h"
#include "../ScreenGrab.h"

namespace ws::portal {
std::unique_ptr<desktop::Hotkeys> makeHotkeys();
std::unique_ptr<desktop::ScreenGrab> makeScreenGrab();
std::unique_ptr<desktop::ScreenCast> makeScreenCast();
}
