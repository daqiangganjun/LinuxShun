#pragma once
#include "Unsupported.h"
#include <functional>
namespace ws {
class Launcher;
void pasteLocalFiles(const QString&,std::function<void(bool)>);
bool rejectCopy(int action, Launcher& launcher);
}
