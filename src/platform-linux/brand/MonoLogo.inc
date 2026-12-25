// logo.svg 的单色版，托盘和 Plasma 部件按主题色画。坐标单位与 logo.svg 相同。
QImage image(int pixels, const QColor& color)
{
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(pixels / 736.0, pixels / 736.0);
    painter.translate(-154, -150);
    painter.setPen(QPen(color, 112, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(QPointF(436, 432), 216, 216);
    QPainterPath tail(QPointF(590, 590));
    tail.cubicTo(668, 668, 706, 776, 818, 776);
    painter.setPen(QPen(color, 124, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(tail);
    return image;
}
