#pragma once
// 嵌套合成器里的按键与指针注入（org_kde_kwin_fake_input，contract-test.sh 已授权）。
#include "fake-input.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QtGui/qguiapplication_platform.h>
#include <cstring>
#include <wayland-client.h>

namespace contract {
class FakeInput {
public:
    FakeInput()
    {
        auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland) return;
        m_display = wayland->display();
        static const wl_registry_listener listener {
            [](void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t version) {
                if (std::strcmp(interface, org_kde_kwin_fake_input_interface.name)) return;
                static_cast<FakeInput*>(data)->m_input = static_cast<org_kde_kwin_fake_input*>(wl_registry_bind(
                    registry, name, &org_kde_kwin_fake_input_interface, std::min(version, 4u)));
            }, [](void*, wl_registry*, uint32_t) {}};
        m_registry = wl_display_get_registry(m_display);
        wl_registry_add_listener(m_registry, &listener, this);
        wl_display_roundtrip(m_display);
        if (m_input) org_kde_kwin_fake_input_authenticate(m_input, "contract", "isolated test compositor");
        wl_display_roundtrip(m_display);
    }
    ~FakeInput()
    {
        if (m_input) org_kde_kwin_fake_input_destroy(m_input);
        if (m_registry) wl_registry_destroy(m_registry);
    }
    bool ready() const { return m_input; }
    void key(uint32_t code, bool down)
    {
        org_kde_kwin_fake_input_keyboard_key(m_input, code, down);
        wl_display_flush(m_display);
    }
    void move(double x, double y)
    {
        org_kde_kwin_fake_input_pointer_motion_absolute(m_input, wl_fixed_from_double(x), wl_fixed_from_double(y));
        wl_display_flush(m_display);
    }
private:
    wl_display* m_display = nullptr;
    wl_registry* m_registry = nullptr;
    org_kde_kwin_fake_input* m_input = nullptr;
};
}
