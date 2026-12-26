#pragma once
// 经注入的 KWin 脚本回报指针位置与其下窗口。
#include "../Pointer.h"

namespace ws::desktop::kde {
// 脚本名取第一个使用者的 "scriptName" 属性；上次异常退出留下的同名脚本用 unloadScript 清掉。
std::unique_ptr<desktop::Pointer> makePointer();
bool unloadScript(const QString& name);
}
