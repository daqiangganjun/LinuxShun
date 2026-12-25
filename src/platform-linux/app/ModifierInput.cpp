#include "ModifierInput.h"
#include "DoubleTapDetector.h"
#include <sys/eventfd.h>
#include <unistd.h>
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
    bool initialized = false;
    bool held[8] {};

    static void added(void* opaque, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
    {
        auto& self = *static_cast<Reader*>(opaque);
        if (!strcmp(name, org_kde_kwin_keystate_interface.name) && version >= 5)
            self.keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(registry, id, &org_kde_kwin_keystate_interface, 5));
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
        if (down) {
            detector.keyDown(code[key], now, 0, 0);
            for (unsigned i = 3; i < 8; ++i) if (i != target && held[i]) detector.unseen();
        } else {
            const bool twice = detector.keyUp(code[key], now, 0, 0);
            if (key != target) return;
            const quint64 first = twice ? now - (uint32_t(now) - detector.firstPressTime()) : 0;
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
            const int wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
            if (wake < 0) qWarning("Cannot allocate modifier stop event");
            else {
                std::stop_callback cancel(stop, [wake] { eventfd_write(wake, 1); });
                pollfd fds[] {{wl_display_get_fd(display), POLLIN, 0}, {wake, POLLIN, 0}};
                while (!stop.stop_requested()) {
                    wl_display_flush(display);
                    if (::poll(fds, 2, -1) < 0) {
                        if (errno == EINTR) continue;
                        break;
                    }
                    if (fds[1].revents || wl_display_dispatch(display) < 0) break;
                }
            }
            if (wake >= 0) ::close(wake);
            org_kde_kwin_keystate_destroy(keys);
        } else qWarning("KWin keystate v5 unavailable");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
    }
};
}
ModifierInput::ModifierInput(const QString& key, std::function<void(quint64,quint64)> trigger)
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
    if (qgetenv("LINUXSHUN_APP_TEST")=="instant") qInfo() << "Action at" << steadyMs();
    m_actions.push_back(steadyMs());
    check();
}
void ModifierInput::release(quint64 time, quint64 first)
{
    if (qgetenv("LINUXSHUN_APP_TEST")=="instant") qInfo() << "Release at" << time << first << "delivered" << steadyMs();
    m_releases.push_back({time,first,steadyMs()});
    check();
}
void ModifierInput::check()
{
    const auto now = steadyMs();
    while (!m_releases.empty() && m_releases.front().received + 250 < now) m_releases.pop_front();
    while (!m_actions.empty() && m_actions.front() + 250 < now) m_actions.pop_front();
    if (m_actions.empty() || m_releases.empty()) return;
    const auto [released, first, received] = m_releases.front();
    m_releases.pop_front();
    m_actions.pop_front();
    if (first && m_firstAccepted >= first && m_firstAccepted < released) {
        m_firstAccepted = 0;
        m_trigger(first, released);
    } else m_firstAccepted = released;
}
}
