#pragma once

#include <QImage>
#include <QPointer>
#include <QScreen>
#include <vector>

namespace ws::capture {
struct Output {
    QPointer<QScreen> screen;
    QString name;
    QRect logical;
    QRect pixels;
    qreal scale;
    QImage image;

    QImage allocateRaw(const QVariantMap& metadata);
    QPoint local(QPointF position) const;
    QRect fromLogical(const QRect& rect) const;
};

void arrange(std::vector<Output>& outputs);
std::vector<Output> currentOutputs();
const Output& nearest(const std::vector<Output>& outputs, QPoint pixel);
// 按给定输出取一帧，只在界面线程或自带事件循环的线程调用。
bool transferFrames(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows);
bool freeze(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows = false);

class WindowList : public QObject {
public:
    WindowList();
    QString recordingWindow(const QRect&) const;
    std::vector<QRect> snapshot(const std::vector<Output>& outputs, QRect* active) const;
private:
    struct Registry;
    Registry* registry = nullptr;
};
}
