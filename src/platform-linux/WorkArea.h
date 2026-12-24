#pragma once

#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

namespace ws::workarea {

// Qt Wayland 可能只给出整屏。四边锚定、独占区为 0 的空表面由合成器告知工作区大小。
// 不提交缓冲区，不显示内容、不取焦。实际窗口也以工作区为原点，由合成器计入左、上面板。
inline QWindow* observe(QScreen* screen)
{
    auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (!wayland || !screen) return nullptr;
    if (auto* known = screen->property("linuxshunWorkArea").value<QWindow*>()) return known;
    auto* probe = new QWindow(screen);
    screen->setProperty("linuxshunWorkArea", QVariant::fromValue(probe));
    QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, probe, [probe,screen](QScreen* removed) {
        if (screen == removed) probe->deleteLater();
    });
    QObject::connect(qGuiApp, &QCoreApplication::aboutToQuit, probe, &QObject::deleteLater);
    QObject::connect(probe, &QObject::destroyed, screen, [screen]{ screen->setProperty("linuxshunWorkArea", {}); });
    probe->setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
    probe->resize(1,1);
    using Layer = LayerShellQt::Window;
    auto* layer = Layer::get(probe);
    layer->setScreen(screen);
    layer->setScope(QStringLiteral("linuxshun-workarea"));
    layer->setLayer(Layer::LayerTop);
    layer->setAnchors(Layer::Anchors(Layer::AnchorLeft) | Layer::AnchorRight | Layer::AnchorTop | Layer::AnchorBottom);
    layer->setExclusiveZone(0);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    layer->setActivateOnShow(false);
    layer->setDesiredSize({0,0});
    probe->show();
    return probe;
}

// 只在启动或首次使用时等合成器答复。热插拔由 probe 的尺寸信号更新，不在事件处理中嵌套派发。
inline void settle()
{
    if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        wl_display_roundtrip(wayland->display());
}

inline QRect relative(QScreen* screen)
{
    if (auto* probe = screen->property("linuxshunWorkArea").value<QWindow*>()) {
        if (probe->size().width() > 1 && probe->size().height() > 1)
            return {screen->geometry().topLeft(), probe->size().boundedTo(screen->size())};
    }
    return screen->availableGeometry();
}
}
