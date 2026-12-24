#pragma once
#include <chrono>
#include <functional>

namespace ws::posix {
// 在线程安全的快照上查询；桌面断开时传空函数。
using IdleProbe = std::function<bool(std::chrono::milliseconds)>;
void setIdleProbe(IdleProbe probe);
bool idleAvailable();
}
