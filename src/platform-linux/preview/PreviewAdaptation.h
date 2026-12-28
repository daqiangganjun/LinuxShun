#pragma once
#include <QString>

// 画出“软件适配状况”到 file，并检查它的交互；返回进程退出码。
int previewAdaptation(const QString& file);
