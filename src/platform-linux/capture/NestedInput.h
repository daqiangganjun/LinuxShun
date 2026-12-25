#pragma once
#include "fake.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QFile>
#include <QTest>
#include <wayland-client.h>
#include <linux/input-event-codes.h>

namespace ws::captureplugin {
class NestedInput {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    org_kde_kwin_fake_input* input = nullptr;
public:
    static bool isolated()
    {
        const auto root = qEnvironmentVariable("WORK");
        return !root.isEmpty() && qEnvironmentVariable("LINUXSHUN_NESTED") == u"1"
            && qEnvironmentVariable("HOME") == root + QStringLiteral("/home")
            && qEnvironmentVariable("XDG_RUNTIME_DIR") == root + QStringLiteral("/run")
            && qEnvironmentVariable("WAYLAND_DISPLAY") == u"wayland-nested"
            && qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(QStringLiteral("unix:path=") + root + QStringLiteral("/run/bus"));
    }
    bool bind()
    {
        if (!isolated())
            return false;
        auto* bus = QDBusConnection::sessionBus().interface();
        if (!bus)
            return false;
        const auto pid = bus->servicePid(QStringLiteral("org.kde.KWin"));
        QFile command(QStringLiteral("/proc/%1/cmdline").arg(pid.value()));
        if (!command.open(QIODevice::ReadOnly))
            return false;
        const auto args = command.readAll().split('\0');
        if (!args.contains("--virtual") || !args.contains("wayland-nested"))
            return false;
        const auto path = qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/wayland-nested");
        display = wl_display_connect(QFile::encodeName(path));
        if (!display)
            return false;
        static const wl_registry_listener globals{
            [](void* data, wl_registry* reg, uint32_t id, const char* name, uint32_t version) {
                if (!strcmp(name, "org_kde_kwin_fake_input") && version >= 5)
                    static_cast<NestedInput*>(data)->input = static_cast<org_kde_kwin_fake_input*>(
                        wl_registry_bind(reg, id, &org_kde_kwin_fake_input_interface, 5));
            }, [](void*, wl_registry*, uint32_t) {}
        };
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &globals, this);
        if (wl_display_roundtrip(display) < 0 || !input)
            return false;
        org_kde_kwin_fake_input_authenticate(input, "capture_flow", "Private virtual KWin test");
        return wl_display_roundtrip(display) >= 0;
    }
    ~NestedInput()
    {
        if (input) org_kde_kwin_fake_input_destroy(input);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
    void move(int x, int y)
    {
        org_kde_kwin_fake_input_pointer_motion_absolute(input, wl_fixed_from_int(x), wl_fixed_from_int(y));
        sync();
    }
    void wheel(int amount)
    {
        org_kde_kwin_fake_input_axis(input, 0, wl_fixed_from_int(amount));
        sync();
    }
    void button(bool press)
    {
        org_kde_kwin_fake_input_button(input, BTN_LEFT, press);
        sync();
    }
    // 按顺序按下，倒序松开。
    void chord(std::initializer_list<uint32_t> codes)
    {
        for (auto it = codes.begin(); it != codes.end(); ++it)
            org_kde_kwin_fake_input_keyboard_key(input, *it, 1);
        for (auto it = codes.end(); it != codes.begin();)
            org_kde_kwin_fake_input_keyboard_key(input, *--it, 0);
        sync();
    }
    void key(uint32_t code)
    {
        org_kde_kwin_fake_input_keyboard_key(input, code, 1);
        org_kde_kwin_fake_input_keyboard_key(input, code, 0);
        sync();
    }
private:
    void sync()
    {
        wl_display_roundtrip(display);
        QTest::qWait(40);
    }
};
}
