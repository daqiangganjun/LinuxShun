#pragma once
#include "IndexService.h"
#include "Settings.h"
#include <QThread>
#include <QTimer>

namespace ws {
struct LinuxVolume {
    QString root;
    bool external;
};
QList<LinuxVolume> selectableVolumes();
void selectRoots(IndexService::Options&, const Settings&, const QList<LinuxVolume>&);
void installIdleProbe(QObject* parent);

struct IndexDesktop {
    QThread worker;
    QObject* context = nullptr;
    QTimer debounce;
    QString directory;
    QStringList skipped;
    std::unique_ptr<IndexService> create(const Settings&, IndexService::Options);
    void close(std::unique_ptr<IndexService>);
};
}
