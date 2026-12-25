#pragma once
#include "Unsupported.h"
#include <functional>
namespace ws {
class Launcher;
// 把剪贴板里的文件复制或移动到文件夹。problem 为空表示成功，否则直接显示；耗时较长时才报告 percent。
void pasteLocalFiles(const QString& folder,std::function<void(QString problem)> done,std::function<void(int percent)> progress={});
bool rejectCopy(int action, Launcher& launcher);
}
