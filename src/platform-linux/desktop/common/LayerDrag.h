#pragma once
#include "../Overlays.h"

#include <QWindow>

// layer-shell 窗口靠改边距移动，指针坐标又相对窗口，两者会互相影响：窗口一动，
// 排在队里的移动事件仍按旧位置换算，位移被重复计算，于是来回跳。
// 这里改用相对指针的位移，它与窗口位置无关。坐标一律是合成器的全局逻辑坐标。
namespace ws::layerdrag {
// 语义见 desktop::DragTracking。
desktop::DragTracking& tracking();
}
