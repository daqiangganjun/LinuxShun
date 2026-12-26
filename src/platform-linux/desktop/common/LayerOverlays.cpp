// 全部 LayerShellQt 调用都在这里：角色、摆放、工作区探测、当前屏幕、气泡。
#include "FocusHandoff.h"
#include "LayerDrag.h"

#include <LayerShellQt/Window>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QtGui/qguiapplication_platform.h>
#include <private/qhighdpiscaling_p.h>
#include <qpa/qplatformwindow_p.h>
#include <wayland-client.h>

#include <cstring>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
using Layer = LayerShellQt::Window;

void commitSurface(QWindow* window)
{
    auto* native = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!window->isVisible() || !native || !native->surface()) return;
    wl_surface_commit(native->surface());
    wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
}

// 边距要随 surface 提交才生效；画面没有变化时 Qt 不会提交，窗口会停着不动，之后一次跳过去。
void moveLayer(QWindow* window, const QMargins& margins)
{
    auto* layer = Layer::get(window);
    if (layer->margins() == margins) return;
    layer->setMargins(margins);
    commitSurface(window);
}

// 提示、名称气泡、历史下拉等“不接受焦点”的子窗口。作为普通顶层窗口时，KWin 会把它放到屏幕中央
// 并交给它键盘：按键丢失，它一关闭搜索框就失去焦点而收起。改成不取键盘的 layer surface。
class BubbleLayers final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() != QEvent::Show) return false;
        auto* bubble = qobject_cast<QWindow*>(object);
        // 菜单由 PopupReveal 处理，预览和季节提示各有自己的摆放。
        if (!bubble || !bubble->flags().testFlag(Qt::WindowDoesNotAcceptFocus)
            || bubble->property("layerWindow").toBool() || bubble->property("previewLayer").toBool()
            || bubble->property("entries").isValid() || bubble->objectName() == u"seasonalThemePrompt") return false;
        auto* owner = bubble->property("bubbleOwner").value<QWindow*>();
        const bool first = !owner;
        if (first) {
            owner = bubble->property("layerOwner").value<QWindow*>();
            if (!owner) owner = bubble->transientParent();
        }
        if (!owner || !owner->property("layerWindow").toBool()) return false;
        bubble->setProperty("bubbleOwner", QVariant::fromValue(owner));
        bubble->setTransientParent(nullptr);
        auto* layer = Layer::get(bubble);
        layer->setScope(u"linuxshun-bubble"_s);
        layer->setLayer(Layer::LayerOverlay);
        layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setExclusiveZone(Layer::get(owner)->exclusionZone());
        layer->setScreen(owner->screen());
        const auto place = [bubble = QPointer(bubble), owner = QPointer(owner)] {
            if (!bubble || !owner) return;
            const auto origin = Layer::get(owner)->margins();
            const auto offset = QHighDpi::toNativeLocalPosition(bubble->position() - owner->position(), owner.data());
            auto* layer = Layer::get(bubble);
            const auto size = QHighDpi::toNativePixels(bubble->size().expandedTo(QSize(1, 1)), owner.data());
            if (layer->desiredSize() != size) layer->setDesiredSize(size);
            moveLayer(bubble, {origin.left() + offset.x(), origin.top() + offset.y(), 0, 0});
        };
        if (first) {
            connect(bubble, &QWindow::xChanged, bubble, place);
            connect(bubble, &QWindow::yChanged, bubble, place);
            connect(bubble, &QWindow::widthChanged, bubble, place);
            connect(bubble, &QWindow::heightChanged, bubble, place);
            connect(Layer::get(owner), &Layer::marginsChanged, bubble, place);
        }
        place();
        return false;
    }
};

bool hasLayerShell()
{
    static const bool found = [] {
        if (QGuiApplication::platformName() != u"wayland") return false;
        // 另开连接查询，不打扰 Qt 的事件队列。
        auto* display = wl_display_connect(nullptr);
        if (!display) return false;
        bool present = false;
        static const wl_registry_listener listener {
            [](void* data, wl_registry*, uint32_t, const char* name, uint32_t) {
                if (!std::strcmp(name, "zwlr_layer_shell_v1")) *static_cast<bool*>(data) = true;
            },
            [](void*, wl_registry*, uint32_t) {}
        };
        auto* registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &listener, &present);
        wl_display_roundtrip(display);
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return present;
    }();
    return found;
}

class LayerOverlays final : public Overlays {
public:
    const char* name() const override { return "layer"; }
    Support support() const override
    {
        if (hasLayerShell()) return {State::Ready, "ok", {}};
        return {State::Unsupported, "no-layer-shell", u"当前桌面没有 layer-shell，浮动窗口按普通窗口处理。"_s};
    }
    quint32 features() const override { return Position | AbovePanels | TakeKeys | PassThrough; }

    Role role(QWindow* window) const override
    {
        auto* layer = Layer::get(window);
        Role role;
        role.scope = layer->scope();
        role.level = Role::Level(layer->layer()); // 两个枚举同序：背景、下、上、覆盖
        role.keys = layer->keyboardInteractivity() == Layer::KeyboardInteractivityExclusive ? Role::Exclusive
            : layer->keyboardInteractivity() == Layer::KeyboardInteractivityOnDemand ? Role::OnDemand : Role::None;
        role.anchors = {};
        const auto anchors = layer->anchors();
        if (anchors & Layer::AnchorTop) role.anchors |= Qt::TopEdge;
        if (anchors & Layer::AnchorBottom) role.anchors |= Qt::BottomEdge;
        if (anchors & Layer::AnchorLeft) role.anchors |= Qt::LeftEdge;
        if (anchors & Layer::AnchorRight) role.anchors |= Qt::RightEdge;
        role.passThrough = window->flags().testFlag(Qt::WindowTransparentForInput);
        role.offset = offset(window);
        role.size = layer->desiredSize();
        role.reserve = layer->exclusionZone();
        role.activate = layer->activateOnShow();
        role.keepWhenDismissed = !layer->closeOnDismissed();
        role.activeScreen = layer->wantsToBeOnActiveScreen();
        return role;
    }
    void apply(QWindow* window, QScreen* screen, const Role& role) override
    {
        // 只改变化了的部分。
        const Role old = this->role(window);
        auto* layer = Layer::get(window);
        if (screen) layer->setScreen(screen);
        if (role.scope != old.scope) layer->setScope(role.scope);
        if (role.level != old.level) layer->setLayer(Layer::Layer(role.level));
        if (role.anchors != old.anchors) {
            Layer::Anchors anchors;
            if (role.anchors & Qt::TopEdge) anchors |= Layer::AnchorTop;
            if (role.anchors & Qt::BottomEdge) anchors |= Layer::AnchorBottom;
            if (role.anchors & Qt::LeftEdge) anchors |= Layer::AnchorLeft;
            if (role.anchors & Qt::RightEdge) anchors |= Layer::AnchorRight;
            layer->setAnchors(anchors);
        }
        if (role.reserve != old.reserve) layer->setExclusiveZone(role.reserve);
        if (role.keys != old.keys)
            layer->setKeyboardInteractivity(role.keys == Role::Exclusive ? Layer::KeyboardInteractivityExclusive
                : role.keys == Role::OnDemand ? Layer::KeyboardInteractivityOnDemand : Layer::KeyboardInteractivityNone);
        if (role.activate != old.activate) layer->setActivateOnShow(role.activate);
        if (role.keepWhenDismissed != old.keepWhenDismissed) layer->setCloseOnDismissed(!role.keepWhenDismissed);
        if (role.activeScreen != old.activeScreen) layer->setWantsToBeOnActiveScreen(role.activeScreen);
        if (role.passThrough != old.passThrough) window->setFlag(Qt::WindowTransparentForInput, role.passThrough);
        if (role.size.isValid() && role.size != old.size) layer->setDesiredSize(role.size);
        // 锚定边换了也要重新写边距。
        if (role.offset != old.offset || role.anchors != old.anchors) {
            const bool right = !(role.anchors & Qt::LeftEdge) && role.anchors & Qt::RightEdge;
            const bool bottom = !(role.anchors & Qt::TopEdge) && role.anchors & Qt::BottomEdge;
            layer->setMargins({right ? 0 : role.offset.x(), bottom ? 0 : role.offset.y(),
                right ? role.offset.x() : 0, bottom ? role.offset.y() : 0});
        }
    }
    QPoint offset(QWindow* window) const override
    {
        auto* layer = Layer::get(window);
        const auto margins = layer->margins();
        const auto anchors = layer->anchors();
        return {!(anchors & Layer::AnchorLeft) && anchors & Layer::AnchorRight ? margins.right() : margins.left(),
            !(anchors & Layer::AnchorTop) && anchors & Layer::AnchorBottom ? margins.bottom() : margins.top()};
    }
    void commit(QWindow* window) override { commitSurface(window); }
    void followMoves(QWindow* owner, QObject* context, std::function<void()> moved) override
    {
        QObject::connect(Layer::get(owner), &Layer::marginsChanged, context, std::move(moved));
    }

    void takeFocus(QQuickWindow* window, const QString&, std::function<void(bool)> done) override
    {
        // KWin 直接把键盘给要求它的 layer 表面，不需要激活令牌。
        if (window && window->property("layerWindow").toBool()) handoff::take(window, std::move(done));
    }
    void dropFocus(QQuickWindow* window) override { handoff::drop(window); }
    void setFocusHooks(FocusHooks hooks) override { handoff::setHooks(std::move(hooks)); }
    void focusHidden(QQuickWindow* window) override { handoff::windowHidden(window); }
    void focusActivated(QQuickWindow* window) override { handoff::windowActivated(window); }
    quint64 focusLosing(QQuickWindow* window) const override { return handoff::windowLosing(window); }
    void yieldFocus(QQuickWindow* window) override { handoff::giveAway(window); }
    void watchKeyboard(QObject* parent) override { handoff::watchKeyboard(parent); }
    void watchBubbles(QObject* parent) override { qApp->installEventFilter(new BubbleLayers(parent)); }
    DragTracking* drag() override { return &layerdrag::tracking(); }

    // 多屏时问 KWin；别的合成器没有这项服务，退回主屏。
    QScreen* activeScreen() const override
    {
        const auto screens = QGuiApplication::screens();
        if (screens.size() > 1) {
            const auto request = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/KWin"_s, u"org.kde.KWin"_s, u"activeOutputName"_s);
            // 只在 KWin 繁忙时才会等，此时窗口也无法显示。超时过短会让窗口开到主屏。
            QDBusReply<QString> output = QDBusConnection::sessionBus().call(request, QDBus::Block, 1000);
            for (auto* screen : screens) if (screen->name() == output.value()) return screen;
            qWarning("Cannot resolve KWin active output");
        }
        return QGuiApplication::primaryScreen();
    }
    // Qt Wayland 可能只给出整屏。四边锚定、独占区为 0 的空表面由合成器告知工作区大小。
    // 不提交缓冲区，不显示内容、不取焦。实际窗口也以工作区为原点，由合成器计入左、上面板。
    QWindow* watchWorkArea(QScreen* screen) override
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
        auto* layer = Layer::get(probe);
        layer->setScreen(screen);
        layer->setScope(u"linuxshun-workarea"_s);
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
    void settle() override
    {
        if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
            wl_display_roundtrip(wayland->display());
    }
    QRect workArea(QScreen* screen) const override
    {
        if (!screen) return {};
        if (auto* probe = screen->property("linuxshunWorkArea").value<QWindow*>()) {
            if (probe->size().width() > 1 && probe->size().height() > 1)
                return {screen->geometry().topLeft(), probe->size().boundedTo(screen->size())};
        }
        return screen->availableGeometry();
    }
};
}
std::unique_ptr<Overlays> makeLayerOverlays() { return std::make_unique<LayerOverlays>(); }
}
