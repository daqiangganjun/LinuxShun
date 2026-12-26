// 窗口列表：吸附和录制窗口。
#include "Desktop.h"
#include "Unsupported.h"

#include <KWayland/Client/plasmavirtualdesktop.h>
#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/registry.h>
#include <QGuiApplication>
#include <QtGui/qguiapplication_platform.h>
#include <algorithm>

using namespace Qt::StringLiterals;
namespace ws::capture {
using namespace KWayland::Client;
struct WindowList::Registry : KWayland::Client::Registry {
    QPointer<PlasmaWindowManagement> management;
    QPointer<PlasmaVirtualDesktopManagement> desktops;
};

WindowList::WindowList()
{
    auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!wayland)
        return;
    registry = new Registry;
    registry->setParent(this);
    connect(registry, &Registry::plasmaWindowManagementAnnounced, this, [this](quint32 name, quint32 version) {
        registry->management = registry->createPlasmaWindowManagement(name, version, registry);
    });
    connect(registry, &Registry::plasmaVirtualDesktopManagementAnnounced, this, [this](quint32 name, quint32 version) {
        registry->desktops = registry->createPlasmaVirtualDesktopManagement(name, version, registry);
    });
    registry->create(wayland->display());
    registry->setup();
}

QString WindowList::recordingWindow(const QRect& region) const
{
    if (registry && registry->management) {
        const auto outputs = currentOutputs();
        if (outputs.empty()) return {};
        const auto& screen=nearest(outputs,region.center());
        const auto order=registry->management->stackingOrderUuids();
        int rank=-1;
        QString id;
        for (auto* window : registry->management->windows()) {
            if (window->isMinimized() || !screen.logical.contains(window->geometry())
                || screen.fromLogical(window->geometry()) != region) continue;
            const int index=order.indexOf(window->uuid());
            if (window->isActive()) return QString::fromUtf8(window->uuid());
            if (index>rank) { rank=index; id=QString::fromUtf8(window->uuid()); }
        }
        return id;
    }
    return {};
}

std::vector<QRect> WindowList::snapshot(const std::vector<Output>& outputs, QRect* active) const
{
    std::vector<QRect> result;
    if (!registry || !registry->management) {
        unsupported("window snapping: check X-KDE-Wayland-Interfaces");
        return result;
    }
    QString desktop;
    if (registry->desktops) {
        for (auto* d : registry->desktops->desktops())
            if (d->isActive())
                desktop = d->id();
    }
    const auto order = registry->management->stackingOrderUuids();
    auto windows = registry->management->windows();
    std::stable_sort(windows.begin(), windows.end(), [&](auto* a, auto* b) {
        if (order.empty())
            return a->isActive() && !b->isActive();
        return order.indexOf(a->uuid()) > order.indexOf(b->uuid());
    });
    for (auto* window : windows) {
        if (window->isMinimized() || window->geometry().isEmpty()
            || (!desktop.isEmpty() && !window->isOnAllDesktops() && !window->plasmaVirtualDesktops().contains(desktop)))
            continue;
        for (const auto& output : outputs) {
            const QRect rect = output.fromLogical(window->geometry());
            if (rect.isEmpty())
                continue;
            if (window->isActive())
                *active |= rect;
            result.push_back(rect);
        }
    }
    return result;
}
}
