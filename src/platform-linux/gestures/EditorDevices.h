#pragma once
#include <QStringList>
namespace desktop {
void watchPrograms(QObject* parent);
QStringList programs();
QString programId(const QString& path);
}
