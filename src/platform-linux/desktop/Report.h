#pragma once
#include <QJsonArray>
#include <QStringList>

namespace ws::desktop {
// 每项能力选了谁、状态和原因，用于 --desktop-report 和诊断包。
QJsonArray report();
QJsonArray report(const QStringList& only); // 只探测列出的能力
int printReport(int argc, char** argv);
}
