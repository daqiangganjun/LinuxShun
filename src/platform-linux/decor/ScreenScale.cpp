#include "WindowDecor.h"
#include <QGuiApplication>
#include <QHash>
#include <QMutex>
#include <QScreen>
#include <wayland-client.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace ws::decor {
namespace {
// 各 wl_output 当前模式的像素宽（旋转后）。
struct Mode {
    wl_output* output;
    int width = 0, height = 0;
    bool rotated = false;
    QByteArray name;
};
// 另开一条连接查询：在 Qt 的连接上多绑定 wl_output，合成器发给窗口的 enter 事件会带上它，Qt 随之崩溃。
std::vector<std::unique_ptr<Mode>> outputModes()
{
    struct Found {
        std::vector<std::unique_ptr<Mode>> modes;
    } found;
    auto* display = wl_display_connect(nullptr);
    if (!display) return {};
    auto* registry = wl_display_get_registry(display);
    static constexpr wl_output_listener output {
        [](void* data, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t transform) {
            static_cast<Mode*>(data)->rotated = transform & 1;
        },
        [](void* data, wl_output*, uint32_t flags, int32_t width, int32_t height, int32_t) {
            if (flags & WL_OUTPUT_MODE_CURRENT) {
                static_cast<Mode*>(data)->width = width;
                static_cast<Mode*>(data)->height = height;
            }
        },
        [](void*, wl_output*) {}, [](void*, wl_output*, int32_t) {},
        [](void* data, wl_output*, const char* name) { static_cast<Mode*>(data)->name = name; },
        [](void*, wl_output*, const char*) {}};
    static constexpr wl_registry_listener listener {
        [](void* data, wl_registry* r, uint32_t id, const char* name, uint32_t version) {
            if (std::strcmp(name, wl_output_interface.name)) return;
            auto& mode = static_cast<Found*>(data)->modes.emplace_back(std::make_unique<Mode>());
            mode->output = static_cast<wl_output*>(wl_registry_bind(r, id, &wl_output_interface, std::min(version, 4u)));
            wl_output_add_listener(mode->output, &output, mode.get());
        },
        [](void*, wl_registry*, uint32_t) {}};
    wl_registry_add_listener(registry, &listener, &found);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);
    for (auto& mode : found.modes) wl_output_destroy(mode->output);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return std::move(found.modes);
}

}

double screenScale(QScreen* screen)
{
    if (!screen || QGuiApplication::platformName() != QStringLiteral("wayland")) return screen ? screen->devicePixelRatio() : 1;
    static QMutex mutex;
    static QHash<QString, double> known; // 名称和逻辑尺寸变了才重查
    const QSize logical = screen->geometry().size();
    const QString key = QStringLiteral("%1 %2x%3").arg(screen->name()).arg(logical.width()).arg(logical.height());
    const QMutexLocker lock(&mutex);
    if (const auto found = known.constFind(key); found != known.cend()) return *found;
    // 缩放是 1/120 的整数倍。
    double scale = screen->devicePixelRatio();
    for (const auto& mode : outputModes()) {
        if (screen->name() != QString::fromUtf8(mode->name) || mode->width <= 0) continue;
        scale = qRound(double(mode->rotated ? mode->height : mode->width) / logical.width() * 120) / 120.;
        break;
    }
    known.insert(key, scale);
    return scale;
}
}
