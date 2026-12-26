#include "LayerDrag.h"
#include "relative-pointer.h"
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QtGui/qguiapplication_platform.h>
#include <qpa/qplatformscreen.h>
#include <LayerShellQt/Window>
#include <linux/input-event-codes.h>
#include <wayland-client.h>

namespace ws::layerdrag {
namespace {
struct State {
    zwp_relative_pointer_manager_v1* manager = nullptr;
    zwp_relative_pointer_v1* relative = nullptr;
    wl_pointer* pointer = nullptr;
    QPointF since;          // 按下以来的位移
    QPointF start, at;      // 跟随开始时与当前的指针位置
    bool moved = false, queued = false;
    QPointer<QWindow> window;
    std::function<void()> step;
} state;

QPointF confine(QPointF p)
{
    QPointF best = p;
    double nearest = -1;
    for (auto* screen : QGuiApplication::screens()) {
        const QRectF rect = screen->handle()->geometry();
        const QPointF inside(qBound(rect.left(), p.x(), rect.right() - 1), qBound(rect.top(), p.y(), rect.bottom() - 1));
        const auto off = inside - p;
        const double distance = off.x() * off.x() + off.y() * off.y();
        if (nearest < 0 || distance < nearest) { nearest = distance; best = inside; }
    }
    return best;
}

void report()
{
    if (!state.step || state.queued) return;
    state.queued = true;
    QMetaObject::invokeMethod(qApp, [] {
        state.queued = false;
        if (state.window && state.window->isVisible() && state.step) state.step();
    }, Qt::QueuedConnection);
}

const zwp_relative_pointer_v1_listener relativeListener {
    [](void*, zwp_relative_pointer_v1*, uint32_t, uint32_t, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t, wl_fixed_t) {
        const QPointF delta(wl_fixed_to_double(dx), wl_fixed_to_double(dy));
        state.since += delta;
        state.moved = true;
        if (!state.step) return;
        state.at = confine(state.at + delta);
        report();
    }
};

void listen(wl_pointer* pointer)
{
    static wl_pointer_listener listener = [] {
        wl_pointer_listener l {};
        l.enter = [](void*, wl_pointer*, uint32_t, wl_surface*, wl_fixed_t, wl_fixed_t) {};
        l.leave = [](void*, wl_pointer*, uint32_t, wl_surface*) {};
        l.motion = [](void*, wl_pointer*, uint32_t, wl_fixed_t, wl_fixed_t) {};
        l.button = [](void*, wl_pointer*, uint32_t, uint32_t, uint32_t button, uint32_t pressed) {
            if (button != BTN_LEFT) return;
            if (pressed == WL_POINTER_BUTTON_STATE_PRESSED) {
                state.since = {};
                state.moved = false;
            }
            state.step = {};
        };
        l.axis = [](void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {};
        l.frame = [](void*, wl_pointer*) {};
        l.axis_source = [](void*, wl_pointer*, uint32_t) {};
        l.axis_stop = [](void*, wl_pointer*, uint32_t, uint32_t) {};
        l.axis_discrete = [](void*, wl_pointer*, uint32_t, int32_t) {};
#ifdef WL_POINTER_AXIS_VALUE120_SINCE_VERSION
        l.axis_value120 = [](void*, wl_pointer*, uint32_t, int32_t) {};
#endif
#ifdef WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE_VERSION
        l.axis_relative_direction = [](void*, wl_pointer*, uint32_t, uint32_t) {};
#endif
        return l;
    }();
    wl_pointer_add_listener(pointer, &listener, nullptr);
}
void release()
{
    state.step = {};
    if (state.relative) zwp_relative_pointer_v1_destroy(std::exchange(state.relative, nullptr));
    if (!state.pointer) return;
    if (wl_pointer_get_version(state.pointer) >= WL_POINTER_RELEASE_SINCE_VERSION) wl_pointer_release(state.pointer);
    else wl_pointer_destroy(state.pointer);
    state.pointer = nullptr;
}

zwp_relative_pointer_manager_v1* bindManager(wl_display* display)
{
    static const wl_registry_listener listener {
        [](void*, wl_registry* registry, uint32_t id, const char* name, uint32_t) {
            if (!state.manager && qstrcmp(name, zwp_relative_pointer_manager_v1_interface.name) == 0)
                state.manager = static_cast<zwp_relative_pointer_manager_v1*>(
                    wl_registry_bind(registry, id, &zwp_relative_pointer_manager_v1_interface, 1));
        },
        [](void*, wl_registry*, uint32_t) {}
    };
    auto* registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &listener, nullptr);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    if (!state.manager) qWarning("Relative pointer unavailable; window dragging may jitter");
    else QObject::connect(qGuiApp, &QCoreApplication::aboutToQuit, qGuiApp, [] {
        release();
        zwp_relative_pointer_manager_v1_destroy(std::exchange(state.manager, nullptr));
    });
    return state.manager;
}
}

static void prepare()
{
    auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    // 启动时 seat 上可能还没有指针设备，拔插鼠标后旧对象也失效，所以每次按 Qt 当前的指针核对。
    static wl_pointer* seen = nullptr;
    if (!wayland || !wayland->seat() || wayland->pointer() == seen) return;
    seen = wayland->pointer();
    static auto* manager = bindManager(wayland->display());
    if (!manager || !state.manager) return;
    release();
    if (!seen) return;
    state.since = {};
    state.moved = false;
    state.pointer = wl_seat_get_pointer(wayland->seat());
    listen(state.pointer);
    state.relative = zwp_relative_pointer_manager_v1_get_relative_pointer(state.manager, state.pointer);
    zwp_relative_pointer_v1_add_listener(state.relative, &relativeListener, nullptr);
}

static bool following(const QWindow* window);
static void follow(QWindow* window, QPointF press, std::function<void()> step)
{
    if (!state.relative || !window || !window->screen() || following(window)) return;
    const auto margins = LayerShellQt::Window::get(window)->margins();
    state.window = window;
    state.start = QPointF(window->screen()->handle()->geometry().topLeft())
        + QPointF(margins.left(), margins.top()) + press;
    state.at = confine(state.start + state.since);
    state.step = std::move(step);
    if (state.moved) report();
}
static bool following(const QWindow* window) { return state.step && state.window == window; }
static std::optional<QPointF> travel()
{
    if (!state.moved || !state.window) return std::nullopt;
    return state.at - state.start;
}
static QPointF pointer() { return state.at; }
static void stop() { state.step = {}; state.window = nullptr; }

desktop::DragTracking& tracking()
{
    struct Tracking final : desktop::DragTracking {
        void prepare() override { layerdrag::prepare(); }
        void follow(QWindow* window, QPointF press, std::function<void()> step) override
        {
            layerdrag::follow(window, press, std::move(step));
        }
        bool following(const QWindow* window) const override { return layerdrag::following(window); }
        std::optional<QPointF> travel() const override { return layerdrag::travel(); }
        QPointF pointer() const override { return layerdrag::pointer(); }
        void stop() override { layerdrag::stop(); }
    };
    static Tracking instance;
    return instance;
}
}
