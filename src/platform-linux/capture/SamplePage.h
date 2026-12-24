#pragma once
#include "LayerImage.h"
#include <QWheelEvent>
#include <QFile>
#include <QRandomGenerator>
#include <QTimer>

namespace ws::captureplugin {
class SamplePage : public capture::LayerImage {
    int scroll = 0;
    QImage page;
    void display()
    {
        image = page.copy(0, scroll, 700, 540);
        update();
    }
public:
    explicit SamplePage(const QString& content)
        : LayerImage(true), page(content)
    {
        display();
        place(QPoint(120, 110), true);
        show();
        QTimer::singleShot(45000, qApp, &QCoreApplication::quit);
    }
    void wheelEvent(QWheelEvent* event) override
    {
        scroll = qBound(0, scroll + (event->angleDelta().y() < 0 ? 145 : -145), page.height() - height());
        display();
    }
    static QImage make()
    {
        QImage page(700, 1900, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        QRandomGenerator random(52);
        QFont font;
        font.setPixelSize(23);
        painter.setFont(font);
        for (int line = 0; line < 40; ++line) {
            const int y = 10 + 48 * line;
            painter.fillRect(12, y, 126, 33, QColor::fromRgb(random.generate()));
            painter.drawText(155, y + 23, QStringLiteral("第 %1 行    长截图拼接验证   %2").arg(line + 1).arg(random.generate()));
            painter.fillRect(570, y + 6, 14 + random.bounded(100), 17, QColor::fromRgb(random.generate()));
        }
        return page;
    }
};
}
