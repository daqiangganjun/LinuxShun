#pragma once
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QScreen>

namespace ws::workarea {
// 上游生成的 panelRect.inc 也用这个名字。
inline QRect relative(QScreen* screen) { return desktop::get<desktop::Overlays>().workArea(screen); }
}
