// 托盘的单色图标：logo-mono.png 是由 render.py 从原图提取的蒙版，这里按主题色上色。
QImage image(int pixels, const QColor& color)
{
    static const QImage mask(QStringLiteral(":/branding/logo-mono.png"));
    QImage image(pixels, pixels, QImage::Format_ARGB32);
    image.fill(color);
    image.setAlphaChannel(mask.scaled(pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
