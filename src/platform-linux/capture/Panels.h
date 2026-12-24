#pragma once
#include "Desktop.h"
#include <QQuickWindow>
#include <functional>

namespace ws::captureplugin {
void placeFileOcr(QQuickWindow* window);
void placePanel(QQuickWindow* window, const capture::Output& output, QPoint at, bool passive = false);
QRect panelRect(QQuickWindow* window);
void lowerPanel(QQuickWindow* window);
void raisePanel(QQuickWindow* window);
void watchBubble(QQuickWindow* window, std::function<void()> close);
}
