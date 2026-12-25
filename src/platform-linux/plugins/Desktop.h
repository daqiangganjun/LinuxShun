#pragma once
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/plasmavirtualdesktop.h>
#include <QGuiApplication>
#include <QPointer>
#include <QRasterWindow>
#include <QScreen>
#include <QPainter>
#include <functional>

namespace ws::plugins {
using namespace KWayland::Client;
struct Desktop : QObject {
    explicit Desktop(QObject* parent);
    QPointer<PlasmaWindowManagement> wm;
    QPointer<PlasmaVirtualDesktopManagement> desktops;
    QPointer<PlasmaWindow> last;
    bool here(PlasmaWindow* w) const;
    bool fullScreen() const;
    QList<PlasmaWindow*> windows() const;
};
Desktop& desktop();
class Layer : public QRasterWindow {
public:
    Layer(QScreen* screen, bool interactive, bool keys = false);
    std::function<void(QPainter&)> draw;
    void paintEvent(QPaintEvent*) override;
    void exposeEvent(QExposeEvent* event) override;
    int shadowRadius = -1; // 不小于 0 时请合成器画阴影
    bool lightShadow = false;
    void place(const QRect& rect);
};
}
