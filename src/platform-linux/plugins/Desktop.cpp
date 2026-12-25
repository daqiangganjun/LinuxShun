#include "Desktop.h"
#include "Unsupported.h"
#include "WindowDecor.h"
#include <KWayland/Client/registry.h>
#include <LayerShellQt/Window>
#include <wayland-client.h>

namespace ws::plugins {
Desktop& desktop()
{
    static QPointer<Desktop> instance;
    if (!instance) instance = new Desktop(qGuiApp);
    return *instance;
}

Desktop::Desktop(QObject* parent) : QObject(parent)
{
    auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!wayland) return;
    auto* registry = new Registry(this);
    connect(registry, &Registry::plasmaWindowManagementAnnounced, this, [this, registry](uint32_t id, uint32_t v) {
        wm = registry->createPlasmaWindowManagement(id, v, registry);
        connect(wm, &PlasmaWindowManagement::activeWindowChanged, this, [this] {
            auto* w = wm->activeWindow();
            if (w && !w->skipTaskbar() && w->pid() != QCoreApplication::applicationPid()) last = w;
        });
    });
    connect(registry, &Registry::plasmaVirtualDesktopManagementAnnounced, this, [this, registry](uint32_t id, uint32_t v) {
        desktops = registry->createPlasmaVirtualDesktopManagement(id, v, registry);
    });
    registry->create(wayland->display());
    registry->setup();
    // 注册表、管理器、窗口及桌面的初始属性分三次到达。
    for (int i = 0; i < 3; ++i) {
        if (wl_display_roundtrip(wayland->display()) < 0) break;
        if (wm) QCoreApplication::sendPostedEvents(wm, QEvent::MetaCall);
    }
    if (!wm) unsupported("KWin plasma window management (check the installed desktop file)");
}
bool Desktop::here(PlasmaWindow* w) const
{
    if (!wm || wm->isShowingDesktop() || !w || w->isMinimized()) return false;
    if (w->isOnAllDesktops() || w->plasmaVirtualDesktops().isEmpty()) return true;
    if (desktops)
        for (auto* d : desktops->desktops())
            if (d->isActive()) return w->plasmaVirtualDesktops().contains(d->id());
    return false;
}
bool Desktop::fullScreen() const
{
    auto* w = wm ? wm->activeWindow() : nullptr;
    return here(w) && w->isFullscreen();
}
QList<PlasmaWindow*> Desktop::windows() const
{
    if (!wm) return {};
    auto list = wm->windows();
    const auto order = wm->stackingOrderUuids();
    std::ranges::stable_sort(list, std::greater<>(), [&](PlasmaWindow* w) { return order.indexOf(w->uuid()); });
    return list;
}

Layer::Layer(QScreen* output, bool interactive, bool keys)
{
    using Shell = LayerShellQt::Window;
    setScreen(output);
    setFlags(Qt::FramelessWindowHint | (interactive ? Qt::WindowFlags{} : Qt::WindowTransparentForInput)
             | (keys ? Qt::WindowFlags{} : Qt::WindowDoesNotAcceptFocus));
    auto f = format();
    f.setAlphaBufferSize(8);
    setFormat(f);
    auto* shell = Shell::get(this);
    shell->setScope(QGuiApplication::desktopFileName());
    shell->setScreen(output);
    shell->setLayer(Shell::LayerOverlay);
    shell->setExclusiveZone(-1);
    shell->setAnchors(Shell::Anchors(Shell::AnchorLeft) | Shell::AnchorTop);
    shell->setKeyboardInteractivity(keys ? Shell::KeyboardInteractivityExclusive : Shell::KeyboardInteractivityNone);
}
void Layer::place(const QRect& rect)
{
    const auto local = rect.topLeft() - screen()->geometry().topLeft();
    auto* shell = LayerShellQt::Window::get(this);
    shell->setMargins({local.x(), local.y(), 0, 0});
    shell->setDesiredSize(rect.size());
    resize(rect.size());
    if (!isVisible()) show();
    update();
}
void Layer::exposeEvent(QExposeEvent* event)
{
    QRasterWindow::exposeEvent(event);
    if (shadowRadius >= 0 && isExposed())
        decor::setShadow(this, lightShadow ? decor::Shadow::Light : decor::Shadow::Standard, shadowRadius);
}
void Layer::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(QRect(QPoint(), size()), Qt::transparent);
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    p.setRenderHint(QPainter::Antialiasing);
    if (draw) draw(p);
}
}
