#include "ModifierInput.h"
#include "DoubleTapDetector.h"
#include "app/activity.h"
#include "app/keystate.h"
#include <QGuiApplication>
#include <QStyleHints>
#include <poll.h>
#include <wayland-client.h>

namespace ws {
std::uint64_t steadyMs();
namespace {
using Key = DoubleTapDetector::Key;
struct Reader {
    ModifierInput* owner;
    unsigned target;
    DoubleTapDetector detector;
    org_kde_kwin_keystate* keys = nullptr;
    ext_idle_notifier_v1* notifier = nullptr;
    ext_idle_notification_v1* idle = nullptr;
    wl_seat* seat = nullptr;
    bool initialized = false;
    bool held[8] {};
    quint64 interrupted = 0;

    static void added(void* opaque, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
    {
        auto& self = *static_cast<Reader*>(opaque);
        if (!strcmp(name, org_kde_kwin_keystate_interface.name) && version >= 5)
            self.keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(registry, id, &org_kde_kwin_keystate_interface, 5));
        if (!strcmp(name, ext_idle_notifier_v1_interface.name) && version >= 2)
            self.notifier = static_cast<ext_idle_notifier_v1*>(wl_registry_bind(registry, id, &ext_idle_notifier_v1_interface, 2));
        if (!strcmp(name, wl_seat_interface.name) && !self.seat)
            self.seat = static_cast<wl_seat*>(wl_registry_bind(registry, id, &wl_seat_interface, 1));
    }
    void watchGap()
    {
        if (!notifier || !seat) return;
        static constexpr ext_idle_notification_v1_listener listener {
            [](void*, ext_idle_notification_v1*) {},
            [](void* ptr, ext_idle_notification_v1*) {
                auto* self = static_cast<Reader*>(ptr);
                if (!self->interrupted) self->interrupted = steadyMs();
            }};
        idle = ext_idle_notifier_v1_get_input_idle_notification(notifier, 1, seat);
        ext_idle_notification_v1_add_listener(idle, &listener, this);
    }
    void edge(unsigned key, unsigned state)
    {
        if (key >= 8 || key < 3) return;
        bool down = state == ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED;
        if (held[key] == down) return;
        held[key] = down;
        if (!initialized) return;
        static constexpr unsigned code[] {0,0,0,0x12,0x11,0x10,0x5b,0xa5};
        const auto now = steadyMs();
        if (key == target && down) {
            if (idle) ext_idle_notification_v1_destroy(std::exchange(idle, nullptr));
            // 空闲恢复也可能来自第二次修饰键按下，两种通知没有共同的事件编号。
            if (interrupted && now > interrupted + 8) detector.unseen();
            interrupted = 0;
        }
        if (down) {
            detector.keyDown(code[key], now, 0, 0);
            for (unsigned i = 3; i < 8; ++i) if (i != target && held[i]) detector.unseen();
        } else {
            const bool twice = detector.keyUp(code[key], now, 0, 0);
            if (key != target) return;
            const quint64 first = twice ? now - (uint32_t(now) - detector.firstPressTime()) : 0;
            if (detector.armed()) watchGap();
            QMetaObject::invokeMethod(owner, [object=owner, now, first] { object->release(now, first); }, Qt::QueuedConnection);
        }
    }
    void run(std::stop_token stop)
    {
        auto* display = wl_display_connect(nullptr);
        if (!display) { qWarning("Cannot connect to KWin modifier state"); return; }
        auto* registry = wl_display_get_registry(display);
        const wl_registry_listener globals {added, [](void*, wl_registry*, uint32_t) {}};
        wl_registry_add_listener(registry, &globals, this);
        wl_display_roundtrip(display);
        if (keys) {
            const org_kde_kwin_keystate_listener listener {
                [](void* p, org_kde_kwin_keystate*, uint32_t key, uint32_t state) { static_cast<Reader*>(p)->edge(key, state); }};
            org_kde_kwin_keystate_add_listener(keys, &listener, this);
            org_kde_kwin_keystate_fetchStates(keys);
            wl_display_roundtrip(display);
            initialized = true;
            pollfd fd {wl_display_get_fd(display), POLLIN, 0};
            while (!stop.stop_requested()) {
                wl_display_flush(display);
                if (poll(&fd, 1, 80) > 0 && wl_display_dispatch(display) < 0) break;
            }
            if (idle) ext_idle_notification_v1_destroy(idle);
            org_kde_kwin_keystate_destroy(keys);
        } else qWarning("KWin keystate v5 unavailable");
        if (seat) wl_seat_destroy(seat);
        if (notifier) ext_idle_notifier_v1_destroy(notifier);
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
    }
};
}
ModifierInput::ModifierInput(const QString& key, std::function<void(quint64)> trigger)
    : m_key(key), m_trigger(std::move(trigger))
{
    const auto type = key == u"Alt" ? Key::Alt : key == u"Shift" ? Key::Shift : Key::Ctrl;
    const unsigned target = type == Key::Ctrl ? 4 : type == Key::Alt ? 3 : 5;
    const unsigned gap = QGuiApplication::styleHints()->mouseDoubleClickInterval();
    m_reader = std::jthread([this, type, target, gap](std::stop_token stop) {
        try {
            Reader reader {this, target, DoubleTapDetector({.maxGapMs=gap, .key=type})};
            reader.run(stop);
        } catch (...) { qWarning("Modifier monitor stopped unexpectedly"); }
    });
}
ModifierInput::~ModifierInput() = default;
void ModifierInput::action()
{
    m_actions.push_back(steadyMs());
    check();
}
void ModifierInput::release(quint64 time, quint64 first)
{
    m_releases.emplace_back(time, first);
    check();
}
void ModifierInput::check()
{
    const auto now = steadyMs();
    while (!m_releases.empty() && m_releases.front().first + 250 < now) m_releases.pop_front();
    while (!m_actions.empty() && m_actions.front() + 250 < now) m_actions.pop_front();
    if (m_actions.empty() || m_releases.empty()) return;
    const auto [released, first] = m_releases.back();
    m_releases.clear();
    m_actions.clear();
    if (first && m_firstAccepted >= first && m_firstAccepted < released) {
        m_firstAccepted = 0;
        m_trigger(first);
    } else m_firstAccepted = released;
}
}
