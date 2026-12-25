#pragma once
// Wayland 没有系统代画的圆角和阴影，这里补上。含 WindowEdge 的窗口等同于 Windows 上交给 DWM 的窗口，
// 含 TitleBar 的是“普通窗口”，可改用系统边框。
#include <QImage>
#include <QColor>
#include <Qt>

class QScreen;
class QWindow;

namespace ws::decor {
enum class Shadow { Standard, Light, None };

// 屏幕的真实缩放倍率。Wayland 下 QScreen::devicePixelRatio() 是向上取整的整数（1.25、1.75 都报 2）。
double screenScale(QScreen* screen);
// 主题三档（Unknown 即跟随系统）。用它代替 QStyleHints::setColorScheme。
void setColorScheme(Qt::ColorScheme wanted);
void registerScreenRatio(); // QML 的 WinScreen.devicePixelRatio

void setNativeWindows(bool on); // 应用绘制：原生窗口
bool nativeWindows();

// 自绘位图窗口（手势卡片、控件查找）用：裁圆角、描 1 设备像素细边，阴影交给合成器。
QImage framed(const QImage& picture, int radius);
void setShadow(QWindow* window, Shadow level, int radius);
}
