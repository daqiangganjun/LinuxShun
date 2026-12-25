#pragma once
#include "IndexService.h"
#include "Settings.h"
#include <QThread>
#include <QTimer>

namespace ws {
struct LinuxVolume {
    QString root;
    bool external;
    bool local = true;
    QString device;
    bool network = false; // cifs、nfs、sshfs 等
    bool operator==(const LinuxVolume&) const = default;
};
struct RootPlan {
    QStringList roots;
    QStringList enabled;
    QStringList blocked;
    QHash<QString,QString> reasons;
    QString problem(QStringView path) const;
};
QList<LinuxVolume> selectableVolumes();
RootPlan selectRoots(IndexService::Options&, const Settings&, const QList<LinuxVolume>&);
QString rootProblem(const Settings&, const QString&);
QString rootProblem(const QString&);
void installIdleProbe(QObject* parent);
struct IndexDesktop {
    QThread worker;
    QObject* context = nullptr;
    QTimer debounce;
    QString directory;
    bool started=false, refreshing=false, again=false, resume=false;
    RootPlan plan;
    std::unique_ptr<IndexService> create(const Settings&, IndexService::Options);
    void monitor(QObject* app);
    void update(QObject* app, IndexService*, const Settings&, IndexService::Options, std::function<void()> updated);
    void close(std::unique_ptr<IndexService>);
};
}
