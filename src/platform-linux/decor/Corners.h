#pragma once
// 圆角与细边的几何，场景节点（WindowDecor.cpp）和位图窗口（RasterFrame.cpp）共用。
#include "WindowDecor.h"
#include <QColor>
#include <QPainter>
#include <QPointF>
#include <QSizeF>
#include <cmath>

namespace ws::decor {
inline constexpr int kRadius = 8; // 与 DWM 的圆角一致
bool active(); // 只在 Wayland 上接管边框
QColor edgeColor();

// corner：0 左上，1 右上，2 右下，3 左下。px 是一个设备像素的逻辑长度。
struct Arc {
    QPointF corner, centre;
    double from, radius;
    int index;
    QPointF at(double r, int step, int steps) const
    {
        const double a = from + M_PI_2 * step / steps;
        return centre + QPointF(std::cos(a), std::sin(a)) * r;
    }
};
inline Arc arcOf(int corner, const QSizeF& size, double radius)
{
    const bool right = corner == 1 || corner == 2, bottom = corner >= 2;
    const QPointF at(right ? size.width() : 0, bottom ? size.height() : 0);
    const QPointF centre(right ? at.x() - radius : radius, bottom ? at.y() - radius : radius);
    return {at, centre, M_PI + M_PI_2 * corner, radius, corner};
}

void paintCorner(QPainter& p, const Arc& arc);
void paintOutline(QPainter& p, const Arc& arc, double px, const QColor& color);
}
