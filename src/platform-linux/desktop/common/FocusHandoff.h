#pragma once
#include "../Overlays.h"

namespace ws::desktop::handoff {
void setHooks(FocusHooks hooks);
void watchKeyboard(QObject* parent);
void take(QQuickWindow* window, std::function<void(bool)> presented);
void drop(QQuickWindow* window);
void windowHidden(QQuickWindow* window);
void windowActivated(QQuickWindow* window);
quint64 windowLosing(QQuickWindow* window);
void giveAway(QQuickWindow* window);
}
