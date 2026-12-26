#pragma once
#include "Layer.h"
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/plasmavirtualdesktop.h>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>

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
}
