#pragma once
#include <QMap>
#include <QString>
#include <QByteArray>
namespace ws {
void handOffSelection(const QByteArray& marker,const QMap<QByteArray,QByteArray>& formats,const QString& folder);
}
