#include <map>
#include "Topmost.h"
#include "Pins.h"
#include "Note.h"
#include "Border.h"
#include <QFileInfo>
#include <QTimer>
#include <QElapsedTimer>
#include <wayland-client.h>

using namespace ws::plugins;
namespace {
HWND handle(PlasmaWindow* w)
{
    if (!w) return nullptr;
    static uintptr_t sequence = 0;
    if (!w->property("handle").isValid()) w->setProperty("handle", qulonglong(++sequence));
    return reinterpret_cast<HWND>(w->property("handle").toULongLong());
}
PlasmaWindow* lookup(HWND h)
{
    if (h && desktop().wm)
        for (auto* w : desktop().wm->windows())
            if (handle(w) == h) return w;
    return nullptr;
}
RECT bounds(QRect r) { return {r.x(), r.y(), r.x()+r.width(), r.y()+r.height()}; }
QRect area(const RECT& r) { return {int(r.left), int(r.top), int(r.right-r.left), int(r.bottom-r.top)}; }
QScreen* screenOf(PlasmaWindow* w)
{
    QScreen* screen = w ? qGuiApp->screenAt(w->geometry().center()) : nullptr;
    return screen ? screen : qGuiApp->primaryScreen();
}
}
bool IsWindow(HWND h) { return lookup(h); }
HWND GetForegroundWindow() { return desktop().wm ? handle(desktop().wm->activeWindow()) : nullptr; }
void GetWindowThreadProcessId(HWND h, DWORD* id)
{
    auto* w = lookup(h);
    *id = w ? w->pid() : 0;
}

namespace topmost {
namespace {
#include "pinDimensions.inc"
#include "pinOutline.inc"
#include "pinStrips.inc"
#include "pinNote.inc"

Facts factsOf(HWND h)
{
    Facts f;
    if (auto* w = lookup(h)) {
        f.visible = true;
        f.iconic = w->isMinimized();
        f.titled = !w->title().isEmpty();
        f.sized = !w->geometry().isEmpty();
        f.shell = w->appId() == u"org.kde.plasmashell" || w->appId() == u"org.kde.krunner";
        f.toolWindow = w->skipTaskbar();
        f.ours = w->pid() == QCoreApplication::applicationPid();
        f.transient = f.toolWindow && !w->parentWindow();
    }
    return f;
}
bool pinned(HWND h) { auto* w = lookup(h); return w && w->isKeepAbove(); }
Window describe(HWND h)
{
    Window item;
    if (auto* w = lookup(h)) {
        item.hwnd = h;
        item.pid = w->pid();
        item.title = w->title().toStdWString();
        item.program = w->appId().toStdWString();
        item.path = QFileInfo(QStringLiteral("/proc/%1/exe").arg(item.pid)).symLinkTarget().toStdWString();
        item.pinned = w->isKeepAbove();
    }
    return item;
}
std::string describeFacts(HWND h) { return "pid=" + std::to_string(describe(h).pid); }
std::vector<Window> windows()
{
    std::vector<Window> all;
    for (auto* w : desktop().windows())
        if (listed(factsOf(handle(w)))) all.push_back(describe(handle(w)));
    return all;
}
HWND resolveForeground(HWND h, HWND fallback)
{
    if (!desktop().wm || desktop().wm->isShowingDesktop()) return nullptr;
    if (!h || factsOf(h).transient) h = fallback;
    return pinnable(factsOf(h)) && desktop().here(lookup(h)) ? h : nullptr;
}
HWND current(HWND fallback) { return resolveForeground(GetForegroundWindow(), fallback); }
void activate(HWND h)
{
    if (auto* w = lookup(h)) w->requestActivate();
}
Result setPinned(HWND h, bool on)
{
    QPointer<PlasmaWindow> w = lookup(h);
    if (!w) return Result::Gone;
    if (w->isKeepAbove() == on) return Result::Done;
    w->requestToggleKeepAbove();
    auto* display = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display();
    wl_display_roundtrip(display);
    if (!w || !lookup(h)) return Result::Gone;
    return w->isKeepAbove() == on ? Result::Done : Result::Refused;
}
Shape shapeOf(HWND h)
{
    auto* w = lookup(h);
    if (!desktop().here(w) || !w->isKeepAbove() || w->isFullscreen()) return {};
    auto* screen = screenOf(w);
    return {bounds(w->geometry()), bounds(screen->geometry()), bounds(screen->availableGeometry()),
            1, true, w->isMaximized(), true, true};
}

class Borders::Impl : public QObject {
public:
    struct Line {
        std::optional<Outline> outline;
        std::vector<std::unique_ptr<Layer>> parts;
    };
    std::map<HWND, Line> lines;
    QColor color;
    QTimer refresh;
    Impl()
    {
        refresh.setSingleShot(true);
        connect(&refresh, &QTimer::timeout, this, &Impl::update);
        if (auto* wm = desktop().wm.data()) connect(wm, &PlasmaWindowManagement::showingDesktopChanged, this, &Impl::queue);
        if (auto* d = desktop().desktops.data()) {
            connect(d, &PlasmaVirtualDesktopManagement::desktopCreated, this, &Impl::trackDesktops);
            trackDesktops();
        }
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Impl::rebuild);
        connect(qGuiApp, &QGuiApplication::screenAdded, this, &Impl::rebuild);
        for (auto* s : qGuiApp->screens()) connect(s, &QScreen::geometryChanged, this, &Impl::rebuild);
    }
    void trackDesktops()
    {
        for (auto* d : desktop().desktops->desktops()) {
            connect(d, &PlasmaVirtualDesktop::activated, this, &Impl::queue, Qt::UniqueConnection);
            connect(d, &PlasmaVirtualDesktop::deactivated, this, &Impl::queue, Qt::UniqueConnection);
        }
        queue();
    }
    void queue() { if (!refresh.isActive()) refresh.start(0); }
    void rebuild()
    {
        for (auto& [h,line] : lines) line = {};
        queue();
    }
    void track(HWND h)
    {
        if (auto* w = lookup(h)) {
            lines.try_emplace(h);
            for (auto signal : {&PlasmaWindow::geometryChanged, &PlasmaWindow::fullscreenChanged,
                 &PlasmaWindow::minimizedChanged, &PlasmaWindow::maximizedChanged, &PlasmaWindow::keepAboveChanged,
                 &PlasmaWindow::unmapped})
                connect(w, signal, this, &Impl::queue, Qt::UniqueConnection);
            connect(w, &PlasmaWindow::plasmaVirtualDesktopEntered, this, &Impl::queue, Qt::UniqueConnection);
            connect(w, &PlasmaWindow::plasmaVirtualDesktopLeft, this, &Impl::queue, Qt::UniqueConnection);
            update();
        }
    }
    void update()
    {
        std::erase_if(lines, [](const auto& p) { return !pinned(p.first); });
        for (auto& [h, line] : lines) {
            auto next = outlineFor(shapeOf(h));
            if (next == line.outline) continue;
            line.outline = next;
            size_t n = 0;
            if (next) for (const auto& strip : stripsOf(*next)) {
                for (auto* s : qGuiApp->screens()) {
                    QRect rect = area(strip).intersected(s->geometry());
                    if (rect.isEmpty()) continue;
                    if (line.parts.size() <= n) line.parts.emplace_back();
                    auto& part = line.parts[n++];
                    if (!part || part->screen() != s) part = std::make_unique<Layer>(s, false);
                    part->draw = [this, next, rect](QPainter& p) {
                        p.translate(-rect.topLeft());
                        const qreal inset = next->thickness / 2.;
                        const qreal r = std::max(0., next->radius - inset);
                        p.setPen(QPen(color, next->thickness));
                        p.drawRoundedRect(QRectF(area(next->frame)).adjusted(inset,inset,-inset,-inset),r,r);
                    };
                    part->place(rect);
                }
            }
            line.parts.resize(n);
        }
    }
};
Borders::Borders() : m_impl(std::make_unique<Impl>()) {}
Borders::~Borders() = default;
void Borders::setColour(std::uint32_t argb) { m_impl->color = QColor::fromRgba(argb); m_impl->rebuild(); }
void Borders::add(HWND h) { m_impl->track(h); }
void Borders::remove(HWND h) { m_impl->lines.erase(h); }
void Borders::clear() { m_impl->lines.clear(); }
HWND Borders::lastActive() const { return handle(desktop().last); }

class Note::Impl {
public:
    Look look;
    QTimer timer;
    QElapsedTimer time;
    std::unique_ptr<Layer> pill;
};
Note::Note() : m_impl(std::make_unique<Impl>()) {}
Note::~Note() = default;
void Note::setLook(const Look& look) { m_impl->look = look; }
void Note::show(HWND h, Tone tone, std::wstring text)
{
    auto& d = *m_impl;
    auto* w = lookup(h);
    auto* s = screenOf(w);
    d.pill = std::make_unique<Layer>(s, false);
    d.pill->shadowRadius = d.look.rounded ? int(kHeight) / 2 : 0;
    d.pill->lightShadow = true;
    QFont font;
    font.setPixelSize(kFont);
    QString label = QString::fromStdWString(text);
    const int width = qMin(int(kWidest), QFontMetrics(font).horizontalAdvance(label) + int(2*kPadding));
    const auto position = [s,width](PlasmaWindow* window) {
        auto pt = notePosition(window ? bounds(window->geometry()) : RECT{},desktop().here(window),
                               bounds(s->availableGeometry()),{width,int(kHeight)},1);
        return QRect(int(pt.x),int(pt.y),width,int(kHeight));
    };
    const QRect start = position(w);
    const auto stay = tone == Tone::Problem ? kProblemStayMs : kStayMs;
    d.time.start();
    d.pill->draw = [=,&d](QPainter& p) {
        const auto ms = d.time.elapsed();
        p.setOpacity(std::clamp(std::min(ms/double(kInMs), (double(stay+kInMs+kOutMs)-ms)/kOutMs), 0., 1.));
        const auto& l = d.look;
        auto fill = tone == Tone::On ? l.accentFill : tone == Tone::Problem ? l.dangerFill : l.background;
        if (!fill) fill = tone == Tone::On ? 0xff0f6cbd : tone == Tone::Problem ? 0xffb3261e : l.dark ? 0xff242424 : 0xffffffff;
        QRectF rect(0.5,0.5,width-1,kHeight-1);
        p.setBrush(QColor::fromRgba(fill));
        p.setPen(QColor::fromRgba(l.edge ? l.edge : 0x30000000));
        p.drawRoundedRect(rect, l.rounded ? kHeight/2 : 0, l.rounded ? kHeight/2 : 0);
        p.setFont(font);
        p.setPen(tone == Tone::Off ? QColor::fromRgba(l.text ? l.text : l.dark ? 0xffffffff : 0xff222222) : QColor(Qt::white));
        p.drawText(rect, Qt::AlignCenter, label);
    };
    QObject::connect(&d.timer, &QTimer::timeout, d.pill.get(), [&d, stay, h, position, previous=start, screen=QPointer<QScreen>(s)]() mutable {
        auto* window = lookup(h);
        if (!screen || (h && (!desktop().here(window) || screenOf(window) != screen))
            || d.time.elapsed() >= qint64(stay+kInMs+kOutMs)) {
            d.timer.stop();
            d.pill->hide();
            return;
        }
        auto current = position(window);
        if (current != previous) d.pill->place(previous = current);
        else d.pill->update();
    });
    d.pill->place(start);
    d.timer.start(kFrameMs);
}
}
