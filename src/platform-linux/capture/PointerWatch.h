#pragma once
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QUuid>
#include <condition_variable>
#include <mutex>

namespace ws::capture {
QString portalToken();
namespace pointerwatch {
struct Sample {
    QPoint pixels;
    QString window;
    bool clear = false;
    quint32 keys = 0;
    qint64 sampled = 0;
};
extern std::mutex state; // 同时保护自动滚动的会话与目标
extern Sample current;
extern std::condition_variable updated;
void initialize(const QString& folder);
void watchRegion(QObject* owner, const QRect& region); // 自动滚动核对选区中心最上层的窗口
void unwatchRegion();
bool ready();
}
}
