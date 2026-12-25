#include "fake-input.h"
#include "../capture/Desktop.h"
#include "../capture/SamplePage.h"
#include <QGuiApplication>
#include <LayerShellQt/Window>
#include <QQuickWindow>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QDeadlineTimer>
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
        && wrapper.readAll().contains("export LINUXSHUN_NESTED=1");
}
void added(void*, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
{
    if (strcmp(name, org_kde_kwin_fake_input_interface.name) == 0 && version >= 4)
        device = static_cast<org_kde_kwin_fake_input*>(wl_registry_bind(registry, id, &org_kde_kwin_fake_input_interface, 4));
}
}
int main(int argc, char** argv)
{

    if (argc != 2 || qgetenv("LINUXSHUN_NESTED") != "1" || qgetenv("WAYLAND_DISPLAY") != "wayland-nested"
        || !qgetenv("WAYLAND_SOCKET").isEmpty()) return 2;
    auto* display = wl_display_connect("wayland-nested");
    if (!display || !nested(display)) { qCritical("Refusing non-private input session"); return 3; }
    if (QByteArrayView(argv[1]) == "reserve") {
        wl_display_disconnect(display);
        QGuiApplication app(argc, argv);
        // 上下各留一条，同时检查可用区域的大小和原点。
        using Layer = LayerShellQt::Window;
        QQuickWindow shelves[2];
        int shown = 0;
        for (const auto edge : {Layer::AnchorTop,Layer::AnchorBottom}) {
            const int height = edge==Layer::AnchorTop ? 36 : 48;
            auto& shelf = shelves[edge==Layer::AnchorBottom];
            shelf.setColor(QColor("#335775"));
            auto* layer = Layer::get(&shelf);
            layer->setScreen(app.primaryScreen());
            layer->setLayer(Layer::LayerTop);
            layer->setAnchors(Layer::Anchors(Layer::AnchorLeft)|Layer::AnchorRight|edge);
            layer->setExclusiveZone(height);
            layer->setDesiredSize({0,height});
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
            shelf.resize(app.primaryScreen()->size().width(),height);
            QObject::connect(&shelf,&QQuickWindow::frameSwapped,&app,[&] {
                if (++shown!=2) return;
                QFile ready(qEnvironmentVariable("WORK")+u"/shelf"_s);
                if (!ready.open(QIODevice::WriteOnly|QIODevice::NewOnly)) app.exit(1);
            },Qt::SingleShotConnection);
            shelf.show();
        }
        return app.exec();
    }
    if (QByteArrayView(argv[1]) == "page") {
        wl_display_disconnect(display);
        QGuiApplication app(argc, argv);
        auto path = qEnvironmentVariable("WORK") + u"/page.png"_s;
        if (!ws::captureplugin::SamplePage::make().save(path)) return 9;
        ws::captureplugin::SamplePage page(path);
        return app.exec();
    }
    if (QByteArrayView(argv[1]) == "snapshot" || QByteArrayView(argv[1]).startsWith("snapshot:")) {
        const auto screen = QString::fromUtf8(argv[1]).section(u':',1);
        wl_display_disconnect(display);
        QGuiApplication app(argc, argv);
        std::vector<ws::capture::Output> outputs;
        QString error;
        if (!ws::capture::freeze(outputs, false, error)) { qCritical() << error; return 6; }
        const auto file = qEnvironmentVariable("WORK") + u"/desktop.png"_s;
        for (const auto& output : outputs)
            if (screen.isEmpty() || output.name == screen) return output.image.save(file) ? 0 : 7;
        qCritical() << "Output not found" << screen;
        return 7;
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
#include "../integration/tests/Input.inc"
    if (mode.startsWith("click-") || mode.startsWith("context-")) {
        const auto coords=QByteArray(argv[1]).split('-');
        if (coords.size()!=3) return 2;
        org_kde_kwin_fake_input_pointer_motion_absolute(device,wl_fixed_from_int(coords.at(1).toInt()),wl_fixed_from_int(coords.at(2).toInt()));
        pause(50);
        const auto button=mode.startsWith("context") ? BTN_RIGHT : BTN_LEFT;
        org_kde_kwin_fake_input_button(device,button,1);
        pause(50);
        org_kde_kwin_fake_input_button(device,button,0);
    } else if (mode.startsWith("keys:")) {
        // keys:125,29,20 按顺序按下，倒序松开。
        const auto codes=QByteArray(argv[1]).mid(5).split(',');
        for (const auto& code : codes) {
            org_kde_kwin_fake_input_keyboard_key(device,code.toUInt(),1);
            pause(20);
        }
        for (auto code=codes.crbegin();code!=codes.crend();++code) {
            org_kde_kwin_fake_input_keyboard_key(device,code->toUInt(),0);
            pause(20);
        }
    } else if (mode=="window-default" || mode=="window-custom") {
        const auto modifier=mode=="window-default"?KEY_LEFTMETA:KEY_LEFTCTRL;
        org_kde_kwin_fake_input_keyboard_key(device,modifier,1);
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTALT,1);
        key(mode=="window-default"?KEY_F:KEY_Y);
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTALT,0);
        org_kde_kwin_fake_input_keyboard_key(device,modifier,0);
    } else if (mode == "script") {
        // 实机脚本逐行下发：m 绝对移动，r 相对移动，d/u 按放鼠标键，kd/ku 按放键盘键。
        QFile in;
        if (!in.open(STDIN_FILENO, QIODevice::ReadOnly | QIODevice::Unbuffered)) return 7;
        for (;;) {
            const auto words = in.readLine().simplified().split(' ');
            if (words.first().isEmpty()) break;
            const auto verb = words.first();
            const auto number = [&](int i) { return words.value(i).toDouble(); };
            if (verb == "m") org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_double(number(1)), wl_fixed_from_double(number(2)));
            else if (verb == "r") org_kde_kwin_fake_input_pointer_motion(device, wl_fixed_from_double(number(1)), wl_fixed_from_double(number(2)));
            else if (verb == "d" || verb == "u")
                org_kde_kwin_fake_input_button(device, words.value(1) == "right" ? BTN_RIGHT : words.value(1) == "middle" ? BTN_MIDDLE : BTN_LEFT, verb == "d");
            else if (verb == "kd" || verb == "ku") org_kde_kwin_fake_input_keyboard_key(device, int(number(1)), verb == "kd");
            else return 5;
            if (wl_display_roundtrip(display) < 0) return 8;
            QThread::msleep(20);
            fputs("ok\n", stdout);
            fflush(stdout);
        }
    } else if (mode == "focus") {
        char action;
        while (::read(STDIN_FILENO,&action,1)==1) {
            if (action == 'z') key(KEY_Z,2);
            else {
                org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
                org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTSHIFT, 1);
                key(action=='s' ? KEY_F9 : KEY_F8,2);
                org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTSHIFT, 0);
                org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
            }
            if (wl_display_roundtrip(display)<0) return 8;
        }
    } else if (mode == "esc") key(KEY_ESC);
    else if (mode == "enter") key(KEY_ENTER);
    else if (mode == "pin") key(KEY_F3);
    else if (mode == "copy") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
        key(KEY_C);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
    } else if (mode == "wheel") {
        org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(391), wl_fixed_from_int(320));
        pause(40);
        for (int i=0;i<4;++i) {
            org_kde_kwin_fake_input_axis(device, 0, wl_fixed_from_int(15));
            pause(300);
        }
    } else if (mode == "capture" || mode == "first-capture" || mode == "read-text" || mode == "clipboard") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
        org_kde_kwin_fake_input_keyboard_key(device, mode=="clipboard" ? KEY_LEFTSHIFT : KEY_LEFTALT, 1);
        pause(25);
        if (mode=="first-capture") released=std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        key(mode=="read-text" ? KEY_J : mode=="clipboard" ? KEY_F8 : KEY_A);
        org_kde_kwin_fake_input_keyboard_key(device, mode=="clipboard" ? KEY_LEFTSHIFT : KEY_LEFTALT, 0);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
    } else if (mode == "region" || mode == "page-region" || mode=="text-region") {
        auto move = [&](int x,int y) {
            org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(x), wl_fixed_from_int(y));
            pause(28);
        };
        const bool page = mode=="page-region";
        const bool words=mode=="text-region";
        move(words ? 559 : page ? 135 : 260,words ? 545 : page ? 130 : 180);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 1);
        pause(38);
        if (words) { move(712,584);move(1020,663); }
        else if (page) { move(560,418); move(784,609); }
        else for (int i = 1; i <= 8; ++i) move(260+i*80,180+i*50);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 0);
    }
    else if (mode == "custom-hold") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 1);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTSHIFT, 1);
        pause(80);
        key(KEY_F8);
        pause(320);
        key(KEY_F8);
        pause(120);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTSHIFT, 0);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTCTRL, 0);
    } else if (mode == "clip-modifier") key(KEY_LEFTCTRL,620);
    else if (mode == "clip-preview" || mode=="preview-key") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTALT, 1);
        pause(30);
        key(mode=="preview-key" ? KEY_U : KEY_P);
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTALT, 0);
    } else if (mode == "clip-drag") {
        auto move = [&](int x, int y) {
            org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(x), wl_fixed_from_int(y));
            pause(80);
        };
        move(630,345);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 1);
        pause(60);
        move(570,350);
        move(515,370);
        move(445,390);
        move(410,400);
        org_kde_kwin_fake_input_button(device, BTN_LEFT, 0);
    } else if (mode == "cancel-mapped" || mode == "cancel-v" || mode == "meta-v" || mode == "rapid-v" || mode == "hold-v") {
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTMETA, 1);
        pause(15);
        key(KEY_V, 12);
        if (mode == "cancel-v" || mode=="cancel-mapped") {
            if (mode=="cancel-mapped") {
                const auto marker=qEnvironmentVariable("WORK")+u"/step-armed"_s;
                QDeadlineTimer deadline(2000);
                while (!deadline.hasExpired() && !QFileInfo::exists(marker)) pause(4);
                if (deadline.hasExpired()) return 11;
            } else pause(120);
            key(KEY_V, 3);
            key(KEY_ESC, 3);
        }
        if (mode == "hold-v") {
            pause(250);
            key(KEY_V);
            pause(120);
        }
        if (mode == "rapid-v") {
            org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(300), wl_fixed_from_int(240));
            pause(15);
            key(KEY_V, 12);
        }
        org_kde_kwin_fake_input_keyboard_key(device, KEY_LEFTMETA, 0);
    }
    else if (mode == "zebra") { key(KEY_Z); key(KEY_E); key(KEY_B); key(KEY_R); key(KEY_A); }
    else if (mode=="double-shift") { key(KEY_LEFTSHIFT); pause(75); key(KEY_LEFTSHIFT); }
    else if (mode == "command-translate") {
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTCTRL,1);
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTALT,1);
        key(KEY_U);
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTALT,0);
        org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTCTRL,0);
    }
    else if (mode == "letter") key(KEY_Z);
    else if (mode == "away") {
        org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(30), wl_fixed_from_int(24));
        pause(35);
    }
    else if (mode == "left" || mode == "right" || mode=="outside") {
        org_kde_kwin_fake_input_pointer_motion_absolute(device, wl_fixed_from_int(mode=="outside" ? 1408 : mode == "left" ? 400 : 2050), wl_fixed_from_int(300));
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
