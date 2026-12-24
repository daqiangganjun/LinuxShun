#pragma once
#include "BackupFiles.h"
#include <memory>
namespace ws::profile {
bool ownedDirectory(const QString& path);
bool safeHistory(const QString& folder);
bool safeFile(const QString& path);
struct Restore {
    static std::shared_ptr<Restore> create(const QString& root);
    QString extract(const QString& zip);
    QString confirm(backupfiles::Parts parts);
    bool valid() const;
    void cancel();
    QString folder;
    QByteArray digest;
};
QString consume(const QString& root, const QString& output);
}
