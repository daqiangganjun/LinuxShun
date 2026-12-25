#include "Desktop.h"
#include <KGlobalAccel>
#include <KWayland/Client/fakeinput.h>
#include <KWayland/Client/registry.h>
#include <wayland-client.h>
#include <linux/input-event-codes.h>
#include <QAction>
#include <QDir>
#include <QMouseEvent>
#include <QSocketNotifier>
#include <cstdio>
#include <unistd.h>

using namespace ws::plugins;
using namespace Qt::StringLiterals;
namespace {
void report(const char* s) { puts(s); fflush(stdout); }
class Target : public QRasterWindow {
public:
    Target(QString title) { setTitle(title); resize(820,540); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(QRect({},size()),QColor(38,54,68));
        p.setPen(Qt::white);
        QFont font;
        font.setPixelSize(26);
        p.setFont(font);
        p.drawText(QRect({},size()),Qt::AlignCenter,title());
    }
    void mousePressEvent(QMouseEvent*) override { report("clicked"); }
};
}
int main(int argc, char** argv)
{
    auto path = qEnvironmentVariable("WORK");
    if (path.isEmpty() || qEnvironmentVariable("LINUXSHUN_NESTED") != u"1" ||
        qEnvironmentVariable("WAYLAND_DISPLAY") != u"wayland-nested" || QDir::homePath() != path + u"/home" ||
        qEnvironmentVariable("XDG_RUNTIME_DIR") != path + u"/run" ||
        !qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(u"unix:path="_s + path + u"/run/bus")) return 2;
    QGuiApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    app.setDesktopFileName(u"org.linuxshun.PluginFixture"_s);
    auto& desk = desktop();
    if (!desk.wm || !desk.desktops) return 3;
    Registry registry;
    FakeInput* inputDevice = nullptr;
    QObject::connect(&registry,&Registry::fakeInputAnnounced,[&](uint32_t id,uint32_t v) {
        inputDevice = registry.createFakeInput(id,v,&registry);
        inputDevice->authenticate(u"Break test"_s,u"Private virtual KWin only"_s);
    });
    auto* display = app.nativeInterface<QNativeInterface::QWaylandApplication>()->display();
    registry.create(display);
    registry.setup();
    wl_display_roundtrip(display);
    if (!inputDevice) return 4;
    Target a(u"Editor 713"_s), b(u"Browser 829"_s);
    a.show();
    QAction shortcut;
    shortcut.setObjectName(u"testpin"_s);
    shortcut.setText(u"Pin fixture"_s);
    shortcut.setProperty("componentName",app.desktopFileName());
    QObject::connect(&shortcut,&QAction::triggered,[]{ report("pressed"); });
    QSocketNotifier input(0,QSocketNotifier::Read);
    QObject::connect(&input,&QSocketNotifier::activated,[&] {
        char cmd;
        if (read(0,&cmd,1) != 1) return app.quit();
        const auto desktops = desk.desktops->desktops();
        switch (cmd) {
        case 'h': inputDevice->requestKeyboardKeyPress(KEY_ESC); break;
        case 'u': inputDevice->requestKeyboardKeyRelease(KEY_ESC); break;
        case 'k':
            if (!KGlobalAccel::self()->setShortcut(&shortcut,{QKeySequence(u"Ctrl+Shift+F8"_s)},KGlobalAccel::NoAutoloading))
                return report("failed");
            break;
        case 'b': b.resize(340,200); b.show(); break;
        case 'm': a.showMinimized(); break;
        case 'x': a.showMaximized(); break;
        case 'n': a.showNormal(); a.requestActivate(); break;
        case 'r': a.resize(640,410); break;
        case 'f': a.showFullScreen(); break;
        case 'd': desk.desktops->requestCreateVirtualDesktop(u"Additional"_s,1); break;
        case '1': if (desktops.isEmpty()) return report("missing"); desktops.front()->requestActivate(); break;
        case '2': if (desktops.size()<2) return report("missing"); desktops[1]->requestActivate(); break;
        case '?':
            for (auto* w : desk.windows()) if (w->title() == a.title()) {
                const auto g = w->geometry();
                printf("%d %d %d %d %d %d %d %d\n",g.x(),g.y(),g.width(),g.height(),
                    int(w->isKeepAbove()),int(w->isMinimized()),int(w->isFullscreen()),int(desk.here(w)));
                fflush(stdout);
                return;
            }
            return report("missing");
        default: return app.quit();
        }
        report("ok");
    });
    report("ready");
    int result = app.exec();
    KGlobalAccel::self()->removeAllShortcuts(&shortcut);
    return result;
}
