#pragma once
#include <QPainter>
#include <QRasterWindow>
#include <QRect>
#include <QScreen>
#include <functional>

namespace ws::plugins {
class Layer : public QRasterWindow {
public:
    Layer(QScreen* screen, bool interactive, bool keys = false);
    std::function<void(QPainter&)> draw;
    void paintEvent(QPaintEvent*) override;
    void exposeEvent(QExposeEvent* event) override;
    int shadowRadius = -1; // 不小于 0 时请合成器画阴影
    bool lightShadow = false;
    void place(const QRect& rect);
};
}
