#pragma once
#include "ClipFiles.h"
#include "ExportLease.h"
#include "platform/ClipboardWatcher.h"

namespace ws::exports {
void recover(const QString& root);
struct Batch {
    Batch(const QString& root,clipfiles::Plan plan);
    Lease lease;
    bool prepare(QStringList& paths);
    QString folder;
    clipfiles::Plan plan;
};
void attach(ClipWrite& write,const ClipStore& store,const std::vector<const Clip*>& clips,const QString& root);
}
