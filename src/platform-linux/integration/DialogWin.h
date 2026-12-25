#pragma once
// 上游对话框搜索条用到的几个窗口调用，以及它在 Linux 上的落点。
#include <windows.h>
#include "FileAttributes.h"
#include <QRect>
#include <QString>
#include <optional>

class QQuickWindow;
class QScreen;

bool IsWindow(HWND dialog);
bool IsWindowVisible(HWND dialog);
bool IsIconic(HWND dialog);
bool IsZoomed(HWND dialog);
bool SetForegroundWindow(HWND dialog);
bool EqualRect(const RECT* a, const RECT* b);

namespace ws::integration {
std::optional<QRect> dialogFrame(HWND dialog); // 全局逻辑坐标
QString dialogProgram(HWND dialog);
QRect workAreaOf(QScreen* screen);
void placeDialogBar(QQuickWindow* window, QScreen* screen, const QRect& rect);
bool toggleDialogBar(); // 搜索条在对话框旁时，键盘在两者之间切换
}
