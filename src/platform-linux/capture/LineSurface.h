#pragma once
#include "LayerImage.h"
#include "LineWindow.h"
#include <QMouseEvent>

namespace ws::captureplugin {
QPoint linePointer();
bool lineModifier(bool shift);
void trackLine(QObject*, bool);
inline HMONITOR lineMonitor(QPoint at, bool fallback = false)
{
    auto outputs = capture::currentOutputs();
    const auto& out = capture::nearest(outputs, at);
    return fallback || out.pixels.contains(at) ? reinterpret_cast<HMONITOR>(out.screen.data()) : nullptr;
}

// Qt 事件交给上游 LineWindow::handle，排序、撤销和卡片命中共用同一实现。
enum { WM_MOUSEMOVE, WM_MOUSELEAVE, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK,
    WM_RBUTTONDOWN, WM_RBUTTONUP, WM_CAPTURECHANGED };
constexpr auto MK_LBUTTON = Qt::LeftButton;

class LineSurface final : public capture::LayerImage {
    LineWindow* line;
public:
    explicit LineSurface(LineWindow* owner) : LayerImage(true), line(owner)
    {
        if (layered)
            desktop::get<desktop::Overlays>().change(this, [](desktop::Role& role) { role.keys = desktop::Role::None; });
    }
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::Leave || e->type() == QEvent::UngrabMouse) {
            const QPoint at;
            line->handle(e->type() == QEvent::Leave ? WM_MOUSELEAVE : WM_CAPTURECHANGED, 0, reinterpret_cast<LPARAM>(&at));
        }
        return LayerImage::event(e);
    }
    void send(UINT message, QMouseEvent* e)
    {
        const auto at = (e->position() * scale).toPoint();
        line->handle(message, e->buttons().toInt(), reinterpret_cast<LPARAM>(&at));
    }
    void mouseMoveEvent(QMouseEvent* e) override { send(WM_MOUSEMOVE, e); }
    void mousePressEvent(QMouseEvent* e) override { send(e->button() == Qt::LeftButton ? WM_LBUTTONDOWN : WM_RBUTTONDOWN, e); }
    void mouseReleaseEvent(QMouseEvent* e) override { send(e->button() == Qt::LeftButton ? WM_LBUTTONUP : WM_RBUTTONUP, e); }
    void mouseDoubleClickEvent(QMouseEvent* e) override { send(WM_LBUTTONDBLCLK, e); }
};
}
