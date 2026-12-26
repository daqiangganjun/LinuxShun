#pragma once
#include "Desktop.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <cmath>

namespace ws::capture {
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
        auto& overlays = desktop::get<desktop::Overlays>();
        layered = QGuiApplication::platformName() == QStringLiteral("wayland")
            && overlays.features() & desktop::Overlays::Position;
        if (layered) {
            overlays.change(this, [interactive](desktop::Role& role) {
                role.scope = QStringLiteral("linuxshun-pin");
                role.reserve = -1;
                role.anchors = Qt::LeftEdge | Qt::TopEdge;
                role.keys = interactive ? desktop::Role::OnDemand : desktop::Role::None;
            });
        }
    }

    void place(QPoint origin, bool top, bool repaint = true)
    {
        const auto out = nearest(currentOutputs(), origin + QPoint(image.width() / 2, image.height() / 2));
        scale = out.scale;
        // 向上取整，窗口容得下整幅图，绘制时才能一个像素对一个像素。
        const QSize size = QSize(qCeil(image.width() / scale - 1e-6), qCeil(image.height() / scale - 1e-6)).expandedTo(QSize(1, 1));
        if (layered) {
            // 映射后换不了输出，先解除映射。
            const bool moved = screen() != out.screen;
            if (moved) {
                if (isVisible())
                    hide();
                setScreen(out.screen);
            }
            desktop::get<desktop::Overlays>().change(this, [&](desktop::Role& role) {
                role.level = top ? desktop::Role::Top : desktop::Role::Below;
                role.size = size;
                role.offset = (origin - out.pixels.topLeft()) / scale;
            }, out.screen);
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
    bool layered = false;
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
