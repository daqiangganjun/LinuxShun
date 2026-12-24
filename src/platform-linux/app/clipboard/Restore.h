#pragma once
#include "ClipBackupFiles.h"

namespace ws::cliprestore {
clipbackup::Summary prepare(const QString& zip, const QString& root);
clipbackup::Started apply(const QString& root);
clipbackup::Started started();
void opened();
bool rollback(const QString& root);
}
