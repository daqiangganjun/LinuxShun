#pragma once
#include <QJsonArray>

namespace ws::desktop {
// 每项能力选了谁、状态和原因，用于 --desktop-report 和诊断包。
QJsonArray report();
int printReport(int argc, char** argv);
}
