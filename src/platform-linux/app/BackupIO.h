#pragma once
#include <QFile>
#include <QString>
namespace ws::backupio {
bool contained(const QString& path, const QString& folder);
bool read(QFile& file);
QString save(const QString& target, const QByteArray& data, bool replace);
}
