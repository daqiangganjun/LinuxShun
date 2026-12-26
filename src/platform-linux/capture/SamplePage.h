#pragma once
#include "LayerImage.h"
#include <QElapsedTimer>
#include <QWheelEvent>
#include <QFile>
#include <QRandomGenerator>
#include <QTimer>

namespace ws::captureplugin {
class SamplePage : public capture::LayerImage {
    int scroll = 0;
    QImage page;
    QString done;
    bool moving = false;
    QElapsedTimer clock;
    void display()
    {
        image = page.copy(0, scroll, 700, 540);
        update();
    }
public:
    // done 非空时，一格滚轮让页面按每秒 kSpeed 像素连续滚过 kDistance，完成后把用时写进 done。
    static constexpr int kSpeed = 3400, kDistance = 6800;
    explicit SamplePage(const QString& content, QPoint origin = {120, 110}, const QString& done = {})
        : LayerImage(true), page(content), done(done)
    {
        display();
        place(origin, true);
        show();
        QTimer::singleShot(45000, qApp, &QCoreApplication::quit);
    }
    void wheelEvent(QWheelEvent* event) override
    {
        if (!done.isEmpty()) {
            if (!clock.isValid()) {
                clock.start();
                moving = true;
                requestUpdate();
            }
            return;
        }
        scroll = qBound(0, scroll + (event->angleDelta().y() < 0 ? 145 : -145), page.height() - height());
        display();
    }
    // 上一帧呈现后（帧回调）才走下一步：合成器忙时画面上不会凭空跳过一段。
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::UpdateRequest && moving) {
            scroll = int(std::min({qint64(kDistance), clock.elapsed() * kSpeed / 1000, qint64(scroll) + 150}));
            display();
            if (scroll == kDistance) {
                moving = false;
                QFile file(done);
                if (file.open(QIODevice::WriteOnly))
                    file.write(QByteArray::number(clock.elapsed()));
            }
        }
        return LayerImage::event(event);
    }
    static QImage make(int lines = 40)
    {
        QImage page(700, 10 + 48 * lines, QImage::Format_RGB32);
        page.fill(Qt::white);
        QPainter painter(&page);
        QRandomGenerator random(52);
        QFont font;
        font.setPixelSize(23);
        painter.setFont(font);
        for (int line = 0; line < lines; ++line) {
            const int y = 10 + 48 * line;
            painter.fillRect(12, y, 126, 33, QColor::fromRgb(random.generate()));
            painter.drawText(155, y + 23, QStringLiteral("第 %1 行    长截图拼接验证   %2").arg(line + 1).arg(random.generate()));
            painter.fillRect(570, y + 6, 14 + random.bounded(100), 17, QColor::fromRgb(random.generate()));
        }
        return page;
    }
};
}
