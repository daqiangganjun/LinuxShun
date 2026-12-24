#include "fake-input.h"
#include "../capture/Desktop.h"
#include <QGuiApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <chrono>
#include <linux/input-event-codes.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace {
org_kde_kwin_fake_input* device;
bool nested(wl_display* display)
{
    const auto work = qEnvironmentVariable("WORK");
    if (work.isEmpty() || QFileInfo(work).canonicalFilePath() != work
        || qEnvironmentVariable("XDG_RUNTIME_DIR") != work + u"/run"_s
        || QDir::homePath() != work + u"/home"_s
        || !qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(u"unix:path="_s + work + u"/run/bus"_s)) return false;
    ucred peer {};
    socklen_t len = sizeof(peer);
    if (getsockopt(wl_display_get_fd(display), SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != getuid()) return false;
    const auto proc = u"/proc/%1/"_s.arg(peer.pid);
    QFile args(proc + u"cmdline"_s);
    if (!args.open(QIODevice::ReadOnly)) return false;
    const auto cmd = args.readAll().split('\0');
    QFile status(proc + u"status"_s);
    if (!status.open(QIODevice::ReadOnly)) return false;
    QByteArray parent;
    for (auto line : status.readAll().split('\n')) if (line.startsWith("PPid:")) parent = line.mid(5).trimmed();
    QFile wrapper(u"/proc/%1/cmdline"_s.arg(QString::fromLatin1(parent)));
    return !cmd.isEmpty() && cmd.first() == "kwin_wayland" && cmd.contains("--virtual")
        && cmd.contains("--socket") && cmd.contains("wayland-nested") && wrapper.open(QIODevice::ReadOnly)
        && wrapper.readAll().contains("export WINSHUN_NESTED=1");
}
void added(void*, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
{
    if (strcmp(name, org_kde_kwin_fake_input_interface.name) == 0 && version >= 4)
        device = static_cast<org_kde_kwin_fake_input*>(wl_registry_bind(registry, id, &org_kde_kwin_fake_input_interface, 4));
}
}
int main(int argc, char** argv)
{

    if (argc != 2 || qgetenv("WINSHUN_NESTED") != "1" || qgetenv("WAYLAND_DISPLAY") != "wayland-nested"
        || !qgetenv("WAYLAND_SOCKET").isEmpty()) return 2;
    auto* display = wl_display_connect("wayland-nested");
    if (!display || !nested(display)) { qCritical("Refusing non-private input session"); return 3; }
    if (QByteArrayView(argv[1]) == "snapshot") {
        wl_display_disconnect(display);
        QGuiApplication app(argc, argv);
        std::vector<ws::capture::Output> outputs;
        QString error;
        if (!ws::capture::freeze(outputs, false, error)) { qCritical() << error; return 6; }
        const auto file = qEnvironmentVariable("WORK") + u"/desktop.png"_s;
        return outputs.front().image.save(file) ? 0 : 7;
    }
    QCoreApplication app(argc, argv);
    auto* registry = wl_display_get_registry(display);
    const wl_registry_listener listener {added, [](void*, wl_registry*, uint32_t) {}};
    wl_registry_add_listener(registry, &listener, nullptr);
    wl_display_roundtrip(display);
    if (!device) { qCritical("No test input interface"); return 4; }
    org_kde_kwin_fake_input_authenticate(device, "LinuxShun integration test", "Private virtual KWin only");
    auto pause = [display](int ms) { wl_display_roundtrip(display); QThread::msleep(ms); };
    auto key = [&](uint32_t code, int hold = 28) {
        org_kde_kwin_fake_input_keyboard_key(device, code, WL_KEYBOARD_KEY_STATE_PRESSED);
        pause(hold);
        org_kde_kwin_fake_input_keyboard_key(device, code, WL_KEYBOARD_KEY_STATE_RELEASED);
    };
    const auto mode = QByteArrayView(argv[1]);
    qint64 released=0;
    if (mode == "esc") key(KEY_ESC);
    else if (mode == "enter") key(KEY_ENTER);
    else if (mode == "pin") key(KEY_F3);
    else if (mode == "capture") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTALT, 1);
        pause(25);
        key(KEY_A);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTALT, 0);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
    } else if (mode == "region") {
        auto move = [&](int x,int y) {
            org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(x), wl_fixed_from_int(y));
            pause(28);
        };
        move(260,180);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 1);
        pause(38);
        for (int i = 1; i <= 8; ++i) move(260+i*80,180+i*50);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 0);
    }
    else if (mode == "letter") key(KEY_Z);
    else if (mode == "away") {
        org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(30), wl_fixed_from_int(24));
        pause(35);
    }
    else if (mode == "left" || mode == "right") {
        org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(mode == "left" ? 400 : 2050), wl_fixed_from_int(300));
        pause(20);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 1);
        pause(20);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 0);
    } else if (mode == "timed" || mode == "double" || mode == "type" || mode == "interrupt" || mode == "move" || mode == "hold") {
        if (mode != "interrupt") key(KEY_LEFTCTRL, mode == "hold" ? 400 : 30);
        pause(62);
        if (mode == "move") {
            org_kde_kwin_fake_input_pointer_motion(device, wl_fixed_from_int(7), wl_fixed_from_int(-2));
            pause(36);
        }
        if (mode == "interrupt") {
            org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
            pause(15);
            key(KEY_U);
            org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
            pause(55);
        }
        if (mode == "timed") {
            org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
            pause(28);
            released=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
            wl_display_flush(display);
        } else key(KEY_LEFTCTRL);
        if (mode == "type") { pause(52); key(KEY_Z); }
    } else return 5;
    wl_display_roundtrip(display);
    wl_display_disconnect(display);
    if (released) printf("%lld\n", static_cast<long long>(released));
}
