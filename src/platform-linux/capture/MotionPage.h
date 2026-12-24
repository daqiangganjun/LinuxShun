#pragma once
#include <QRasterWindow>
#include <QPainter>
#include <QTimer>
namespace ws::captureplugin {
class MotionPage final : public QRasterWindow {
    QTimer tick;
    int phase=0;
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(QRect({},size()),QColor(24,118,156));
        p.fillRect((phase*11) % (width()-100),height()/2,100,120,QColor(248,178,25));
        p.setPen(Qt::white);
        p.setFont(QFont(QStringLiteral("DejaVu Sans"),30));
        p.drawText(85,100,QStringLiteral("LinuxShun   %1").arg(phase));
        ++phase;
    }
public:
    MotionPage()
    {
        setTitle(QStringLiteral("Recording motion test"));
        connect(&tick,&QTimer::timeout,this,[this]{update();});
        tick.start(15);
    }
};
}
