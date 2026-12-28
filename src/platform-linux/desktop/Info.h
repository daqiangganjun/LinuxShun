#pragma once
// 粗略的桌面信息：给插件、运行状况页、--desktop-report 和诊断包共用。不含用户名、主机名和路径。
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace ws::desktop {
// os、kernel、arch、session、desktop、windowManager、fileManager、linuxshun。读不到的为空串。
// root 只给测试用：版本文件从它下面读。
QJsonObject basics(const QString& root = {});
// basics() 加上 capabilities。only 只查列出的能力。
QJsonObject info(const QStringList& only);
QJsonObject info();
}
