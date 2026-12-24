#pragma once
#include <QByteArray>
namespace ws::plugin::sandbox {
// 编译好的 seccomp 规则。processes 为 false 时只能建线程，不能起子进程。
QByteArray syscallFilter(bool processes);
}
