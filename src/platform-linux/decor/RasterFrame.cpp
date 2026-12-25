#include "Corners.h"
#include "Shadows.h"
#include <QGuiApplication>
#include <QPainterPath>
#include <QStyleHints>

namespace ws::decor {
bool active() { return QGuiApplication::platformName() == QStringLiteral("wayland"); }
QColor edgeColor()
{
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark
        ? QColor(255, 255, 255, 36) : QColor(0, 0, 0, 40);
}

void paintCorner(QPainter& p, const Arc& arc)
{
    QPainterPath outside;
    outside.addRect(QRectF(arc.corner, arc.centre).normalized());
    QPainterPath disc;
    disc.addEllipse(arc.centre, arc.radius, arc.radius);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    p.fillPath(outside.subtracted(disc), Qt::black);
    p.restore();
}
void paintOutline(QPainter& p, const Arc& arc, double px, const QColor& color)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, px));
    p.setBrush(Qt::NoBrush);
    const double r = arc.radius - px / 2;
    p.drawArc(QRectF(arc.centre - QPointF(r, r), QSizeF(2 * r, 2 * r)), 16 * (180 - 90 * arc.index), -16 * 90);
    p.restore();
}

QImage framed(const QImage& picture, int corner)
{
    if (!active()) return picture;
    QImage out = picture;
    const double dpr = out.devicePixelRatio(), px = 1 / dpr;
    const QSizeF size = out.deviceIndependentSize();
    const double radius = corner;
    const QColor edge = edgeColor();
    QPainter p(&out);
    if (radius > 0)
        for (int i = 0; i < 4; ++i) {
            paintCorner(p, arcOf(i, size, radius));
            paintOutline(p, arcOf(i, size, radius), px, edge);
        }
    const double w = size.width(), h = size.height();
    p.fillRect(QRectF(radius, 0, w - 2 * radius, px), edge);
    p.fillRect(QRectF(radius, h - px, w - 2 * radius, px), edge);
    p.fillRect(QRectF(0, radius ? radius : px, px, h - 2 * (radius ? radius : px)), edge);
    p.fillRect(QRectF(w - px, radius ? radius : px, px, h - 2 * (radius ? radius : px)), edge);
    return out;
}
void setShadow(QWindow* window, Shadow level, int radius)
{
    static const auto backend = kwinShadows();
    if (active()) backend->apply(window, level, radius);
}
}
