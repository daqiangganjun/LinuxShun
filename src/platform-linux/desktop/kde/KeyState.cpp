#include "KeyState.h"

#include <QMetaObject>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <future>
#include <thread>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::desktop::kde {
org_kde_kwin_keystate* bindKeyState(wl_registry* registry, uint32_t id, const char* name, uint32_t version,
                                    const org_kde_kwin_keystate_listener& listener, void* data)
{
    if (version < 5 || std::strcmp(name, org_kde_kwin_keystate_interface.name)) return nullptr;
    auto* keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(registry, id, &org_kde_kwin_keystate_interface, 5));
    org_kde_kwin_keystate_add_listener(keys, &listener, data);
    org_kde_kwin_keystate_fetchStates(keys);
    return keys;
}

namespace {
quint64 steadyNow()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// 自己的连接和线程：时间戳取自读取线程，不受界面卡顿影响。
class KeyState final : public desktop::ModifierKeys {
public:
    KeyState()
    {
        std::promise<bool> opened;
        auto ready = opened.get_future();
        m_reader = std::jthread([this, opened = std::move(opened)](std::stop_token stop) mutable { run(stop, std::move(opened)); });
        // 合成器忙时不让启动多等；稍后到的结果经 supportChanged 通知。
        if (ready.wait_for(std::chrono::milliseconds(90)) == std::future_status::ready && !ready.get()) m_failed = true;
    }
    const char* name() const override { return "kde"; }
    Support support() const override
    {
        if (!m_failed) return {State::Ready, "ok", {}};
        return {State::Unsupported, "no-keystate", u"当前桌面不向程序提供修饰键状态。"_s};
    }
    Qt::KeyboardModifiers held() const override { return Qt::KeyboardModifiers(m_held.load()); }

private:
    void key(uint32_t index, uint32_t state)
    {
        static constexpr Qt::Key keys[] {Qt::Key_unknown, Qt::Key_unknown, Qt::Key_unknown,
            Qt::Key_Alt, Qt::Key_Control, Qt::Key_Shift, Qt::Key_Meta, Qt::Key_AltGr};
        static constexpr Qt::KeyboardModifier mods[] {Qt::NoModifier, Qt::NoModifier, Qt::NoModifier,
            Qt::AltModifier, Qt::ControlModifier, Qt::ShiftModifier, Qt::MetaModifier, Qt::GroupSwitchModifier};
        if (index < 3 || index >= 8) return;
        const bool down = state == ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED;
        if (bool(m_down & (1u << index)) == down) return;
        m_down ^= 1u << index;
        m_held = down ? (m_held.load() | int(mods[index])) : (m_held.load() & ~int(mods[index]));
        if (!m_live) return; // 启动时已经按着的键不算一次按下
        const auto now = steadyNow();
        QMetaObject::invokeMethod(this, [this, key = keys[index], down, now] { emit edge(key, down, now); }, Qt::QueuedConnection);
    }
    void run(std::stop_token stop, std::promise<bool> opened)
    {
        static const org_kde_kwin_keystate_listener states {
            [](void* data, org_kde_kwin_keystate*, uint32_t key, uint32_t state) { static_cast<KeyState*>(data)->key(key, state); }};
        static const wl_registry_listener globals {
            [](void* data, wl_registry* registry, uint32_t id, const char* name, uint32_t version) {
                auto* self = static_cast<KeyState*>(data);
                if (!self->m_keys) self->m_keys = bindKeyState(registry, id, name, version, states, self);
            }, [](void*, wl_registry*, uint32_t) {}};
        auto* display = wl_display_connect(nullptr);
        wl_registry* registry = nullptr;
        if (display) {
            registry = wl_display_get_registry(display);
            wl_registry_add_listener(registry, &globals, this);
            wl_display_roundtrip(display);
            if (m_keys) wl_display_roundtrip(display);
        }
        opened.set_value(m_keys != nullptr);
        if (m_keys) {
            m_live = true;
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
                ::close(wake);
            }
            org_kde_kwin_keystate_destroy(m_keys);
        } else {
            qWarning("KWin keystate v5 unavailable");
            m_failed = true;
            QMetaObject::invokeMethod(this, [this] { emit supportChanged(); }, Qt::QueuedConnection);
        }
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
    org_kde_kwin_keystate* m_keys = nullptr;
    uint32_t m_down = 0;
    std::atomic<int> m_held {0};
    std::atomic<bool> m_failed {false};
    bool m_live = false;
    std::jthread m_reader; // 最后声明，最先停止
};
}
std::unique_ptr<desktop::ModifierKeys> makeModifierKeys() { return std::make_unique<KeyState>(); }
}
