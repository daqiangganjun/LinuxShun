#pragma once
#include "Desktop.h"
#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <cmath>

namespace ws::capture {
using Layer = LayerShellQt::Window;

class LayerImage : public QRasterWindow {
public:
    explicit LayerImage(bool interactive = false)
    {
        setFlags(Qt::FramelessWindowHint | Qt::Tool);
        auto f = format();
        f.setAlphaBufferSize(8);
        setFormat(f);
        if (!interactive)
            setFlag(Qt::WindowTransparentForInput);
        if (QGuiApplication::platformName() == QStringLiteral("wayland")) {
            layer = Layer::get(this);
            layer->setScope(QStringLiteral("linuxshun-pin"));
            layer->setExclusiveZone(-1);
            layer->setAnchors(Layer::Anchors(Layer::AnchorLeft) | Layer::AnchorTop);
            layer->setKeyboardInteractivity(interactive ? Layer::KeyboardInteractivityOnDemand : Layer::KeyboardInteractivityNone);
        }
    }

    void place(QPoint origin, bool top, bool repaint = true)
    {
        const auto out = nearest(currentOutputs(), origin + QPoint(image.width() / 2, image.height() / 2));
        scale = out.scale;
        // 向上取整，窗口容得下整幅图，绘制时才能一个像素对一个像素。
        const QSize size = QSize(qCeil(image.width() / scale - 1e-6), qCeil(image.height() / scale - 1e-6)).expandedTo(QSize(1, 1));
        if (layer) {
            if (layer->screen() != out.screen) {
                if (isVisible())
                    hide();
                setScreen(out.screen);
                layer->setScreen(out.screen);
            }
            layer->setLayer(top ? Layer::LayerTop : Layer::LayerBottom);
            layer->setDesiredSize(size);
            const QPoint offset = (origin - out.pixels.topLeft()) / scale;
            layer->setMargins({offset.x(), offset.y(), 0, 0});
        } else {
            setPosition(origin);
        }
        resize(size);
        if (repaint || !isVisible())
            update();
    }

    QImage image;
    double alpha = 1;
    qreal scale = 1;
    Layer* layer = nullptr;
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(QRect({}, size()), Qt::transparent);
        painter.setOpacity(alpha);
        const QSizeF exact = QSizeF(image.size()) / devicePixelRatio();
        const bool fits = std::abs(exact.width() - width()) <= 1 && std::abs(exact.height() - height()) <= 1;
        painter.drawImage(fits ? QRectF({}, exact) : QRectF(QPointF(), QSizeF(size())), image, QRectF({}, QSizeF(image.size())));
    }
};
}
