#pragma once
#include <QPointF>
#include <QWindow>
#include <functional>
#include <optional>

// layer-shell 窗口靠改边距移动，指针坐标又相对窗口，两者会互相影响：窗口一动，
// 排在队里的移动事件仍按旧位置换算，位移被重复计算，于是来回跳。
// 这里改用相对指针的位移，它与窗口位置无关。坐标一律是合成器的全局逻辑坐标。
namespace ws::layerdrag {
void prepare();
// 开始跟随：press 是按下左键时指针在窗口内的位置（合成器单位）。之后每次位移调用 step。
void follow(QWindow* window, QPointF press, std::function<void()> step);
bool following(const QWindow* window);
// 按下以来的位移。这次按下后没收到过相对位移（绝对定位设备、合成器不支持）时为空。
std::optional<QPointF> travel();
// 跟随中的指针位置，已限制在各屏幕之内。
QPointF pointer();
void stop();
}
