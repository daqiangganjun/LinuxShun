#include "Layer.h"
#include "WindowDecor.h"
#include <LayerShellQt/Window>
#include <QGuiApplication>

namespace ws::plugins {
Layer::Layer(QScreen* output, bool interactive, bool keys)
{
    using Shell = LayerShellQt::Window;
    setScreen(output);
    setFlags(Qt::FramelessWindowHint | (interactive ? Qt::WindowFlags{} : Qt::WindowTransparentForInput)
             | (keys ? Qt::WindowFlags{} : Qt::WindowDoesNotAcceptFocus));
    auto f = format();
    f.setAlphaBufferSize(8);
    setFormat(f);
    auto* shell = Shell::get(this);
    shell->setScope(QGuiApplication::desktopFileName());
    shell->setScreen(output);
    shell->setLayer(Shell::LayerOverlay);
    shell->setExclusiveZone(-1);
    shell->setAnchors(Shell::Anchors(Shell::AnchorLeft) | Shell::AnchorTop);
    shell->setKeyboardInteractivity(keys ? Shell::KeyboardInteractivityExclusive : Shell::KeyboardInteractivityNone);
}
void Layer::place(const QRect& rect)
{
    const auto local = rect.topLeft() - screen()->geometry().topLeft();
    auto* shell = LayerShellQt::Window::get(this);
    shell->setMargins({local.x(), local.y(), 0, 0});
    shell->setDesiredSize(rect.size());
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
