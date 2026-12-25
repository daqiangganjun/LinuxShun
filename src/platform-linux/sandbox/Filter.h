#pragma once
#include <QByteArray>

namespace ws::plugin::sandbox {
struct Calls {
    bool processes = true; // 可以起子进程
    bool outgoing = true; // 可以用 TCP 向外连
    bool udp = true;
};
// bubblewrap --seccomp 用的 BPF 程序。空表示这个架构没有规则，不能运行插件。
QByteArray syscallFilter(const Calls& calls);
}
