#pragma once
#include <QQuickWindow>
#include <functional>

namespace ws::layerfocus {
using Ticket = quint64;
void acquire(QQuickWindow* window, std::function<void()> presented = {});
void hidden(QQuickWindow* window);
void activated(QQuickWindow* window);
Ticket losing(QQuickWindow* window);
// 自己的普通窗口要打开时，停止取焦并把键盘让给它。
void yield(QQuickWindow* window);
}
