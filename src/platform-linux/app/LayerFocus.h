#pragma once
#include <QQuickWindow>
#include <functional>

namespace ws::layerfocus {
using Ticket = quint64;
void acquire(QQuickWindow* window, std::function<void()> presented = {});
void hidden(QQuickWindow* window);
void activated(QQuickWindow* window);
Ticket losing(QQuickWindow* window);
}
