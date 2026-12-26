#pragma once
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QScreen>

namespace ws {
inline QScreen* kwinActiveOutput() { return desktop::get<desktop::Overlays>().activeScreen(); }
}
