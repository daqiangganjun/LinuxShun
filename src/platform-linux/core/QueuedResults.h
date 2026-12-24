#pragma once
#include "SearchEngine.h"

// 与启动器一样在接收线程处理结果，避免工作线程在 QSignalSpy::wait 之前送达。
class QueuedResults final : public QObject {
    Q_OBJECT
public:
    explicit QueuedResults(ws::SearchEngine& engine)
    {
        connect(&engine, &ws::SearchEngine::resultsReady, this, &QueuedResults::ready, Qt::QueuedConnection);
    }
signals:
    void ready(quint64 id, const ws::SearchResults& rows, qint64 total, qint64 elapsedUs);
};
