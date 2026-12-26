#include "Layer.h"
#include "WindowDecor.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QGuiApplication>

namespace ws::plugins {
Layer::Layer(QScreen* output, bool interactive, bool keys)
{
    setScreen(output);
    setFlags(Qt::FramelessWindowHint | (interactive ? Qt::WindowFlags{} : Qt::WindowTransparentForInput)
             | (keys ? Qt::WindowFlags{} : Qt::WindowDoesNotAcceptFocus));
    auto f = format();
    f.setAlphaBufferSize(8);
    setFormat(f);
    desktop::get<desktop::Overlays>().change(this, [&](desktop::Role& role) {
        role.scope = QGuiApplication::desktopFileName();
        role.level = desktop::Role::Overlay;
        role.reserve = -1;
        role.anchors = Qt::LeftEdge | Qt::TopEdge;
        role.passThrough = !interactive;
        role.keys = keys ? desktop::Role::Exclusive : desktop::Role::None;
    }, output);
}
void Layer::place(const QRect& rect)
{
    const auto local = rect.topLeft() - screen()->geometry().topLeft();
    desktop::get<desktop::Overlays>().change(this, [&](desktop::Role& role) {
        role.offset = local;
        role.size = rect.size();
    });
    resize(rect.size());
    if (!isVisible()) show();
    update();
}
void Layer::exposeEvent(QExposeEvent* event)
{
    QRasterWindow::exposeEvent(event);
    if (shadowRadius >= 0 && isExposed())
        decor::setShadow(this, lightShadow ? decor::Shadow::Light : decor::Shadow::Standard, shadowRadius);
}
void Layer::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint(), size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    if (draw) draw(p);
}
}
