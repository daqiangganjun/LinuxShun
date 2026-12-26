#pragma once
#include "Layer.h"
#include "desktop/Select.h"
#include "desktop/WindowList.h"
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>

namespace ws::plugins {
using WindowInfo = ws::desktop::WindowInfo;
ws::desktop::WindowList& windows(); // 首次调用时等初始状态到齐
std::optional<WindowInfo> activeWindow();
bool here(const WindowInfo& window); // 当前桌面上看得见
bool fullScreen();
quint64 lastExternal(); // 最近一个在任务栏上的外部窗口的出现次序，0 为没有
}
