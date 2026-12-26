#include <map>
#include "Topmost.h"
#include "Pins.h"
#include "Note.h"
#include "Border.h"
#include <QFileInfo>
#include <QTimer>
#include <QElapsedTimer>

using namespace ws::plugins;
namespace {
HWND handle(const std::optional<WindowInfo>& w) { return w ? reinterpret_cast<HWND>(uintptr_t(w->order)) : nullptr; }
std::optional<WindowInfo> lookup(HWND h) { return h ? windows().byOrder(uintptr_t(h)) : std::nullopt; }
bool has(const WindowInfo& w, WindowInfo::Flag flag) { return w.flags & flag; }
RECT bounds(QRect r) { return {r.x(), r.y(), r.x()+r.width(), r.y()+r.height()}; }
QRect area(const RECT& r) { return {int(r.left), int(r.top), int(r.right-r.left), int(r.bottom-r.top)}; }
QScreen* screenOf(const std::optional<WindowInfo>& w)
{
    QScreen* screen = w ? qGuiApp->screenAt(w->frame.center()) : nullptr;
    return screen ? screen : qGuiApp->primaryScreen();
}
}
bool IsWindow(HWND h) { return lookup(h).has_value(); }
HWND GetForegroundWindow() { return handle(activeWindow()); }
void GetWindowThreadProcessId(HWND h, DWORD* id)
{
    const auto w = lookup(h);
    *id = w ? w->pid : 0;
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
    if (const auto w = lookup(h)) {
        f.visible = true;
        f.iconic = has(*w, WindowInfo::Minimized);
        f.titled = !w->title.isEmpty();
        f.sized = !w->frame.isEmpty();
        f.shell = w->app == u"org.kde.plasmashell" || w->app == u"org.kde.krunner";
        f.toolWindow = has(*w, WindowInfo::SkipTaskbar);
        f.ours = w->pid == QCoreApplication::applicationPid();
        f.transient = f.toolWindow && w->parent.isEmpty();
    }
    return f;
}
bool pinned(HWND h) { const auto w = lookup(h); return w && has(*w, WindowInfo::KeepAbove); }
Window describe(HWND h)
{
    Window item;
    if (const auto w = lookup(h)) {
        item.hwnd = h;
        item.pid = w->pid;
        item.title = w->title.toStdWString();
        item.program = w->app.toStdWString();
        item.path = QFileInfo(QStringLiteral("/proc/%1/exe").arg(item.pid)).symLinkTarget().toStdWString();
        item.pinned = has(*w, WindowInfo::KeepAbove);
    }
    return item;
}
std::string describeFacts(HWND h) { return "pid=" + std::to_string(describe(h).pid); }
std::vector<Window> windows()
{
    std::vector<Window> all;
    for (const auto& w : ws::plugins::windows().windows()) {
        const auto h = handle(w);
        if (listed(factsOf(h))) all.push_back(describe(h));
    }
    return all;
}
HWND resolveForeground(HWND h, HWND fallback)
{
    if (ws::plugins::windows().showingDesktop()) return nullptr;
    if (!h || factsOf(h).transient) h = fallback;
    const auto w = lookup(h);
    return pinnable(factsOf(h)) && w && here(*w) ? h : nullptr;
}
HWND current(HWND fallback) { return resolveForeground(GetForegroundWindow(), fallback); }
void activate(HWND h)
{
    if (const auto w = lookup(h)) ws::plugins::windows().request(w->id, ws::desktop::WindowList::Action::Activate);
}
Result setPinned(HWND h, bool on)
{
    auto w = lookup(h);
    if (!w) return Result::Gone;
    if (has(*w, WindowInfo::KeepAbove) == on) return Result::Done;
    ws::plugins::windows().request(w->id, ws::desktop::WindowList::Action::ToggleKeepAbove);
    ws::plugins::windows().sync();
    w = lookup(h);
    if (!w) return Result::Gone;
    return has(*w, WindowInfo::KeepAbove) == on ? Result::Done : Result::Refused;
}
Shape shapeOf(HWND h)
{
    const auto w = lookup(h);
    if (!w || !here(*w) || !has(*w, WindowInfo::KeepAbove) || has(*w, WindowInfo::FullScreen)) return {};
    auto* screen = screenOf(w);
    return {bounds(w->frame), bounds(screen->geometry()), bounds(screen->availableGeometry()),
            1, true, has(*w, WindowInfo::Maximized), true, true};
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
        connect(&ws::plugins::windows(), &ws::desktop::WindowList::changed, this, [this] {
            if (!lines.empty()) queue();
        });
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Impl::rebuild);
        connect(qGuiApp, &QGuiApplication::screenAdded, this, &Impl::rebuild);
        for (auto* s : qGuiApp->screens()) connect(s, &QScreen::geometryChanged, this, &Impl::rebuild);
    }
    void queue() { if (!refresh.isActive()) refresh.start(0); }
    void rebuild()
    {
        for (auto& [h,line] : lines) line = {};
        queue();
    }
    void track(HWND h)
    {
        if (lookup(h)) {
            lines.try_emplace(h);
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
HWND Borders::lastActive() const { return handle(ws::plugins::windows().byOrder(ws::plugins::lastExternal())); }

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
    const auto w = lookup(h);
    auto* s = screenOf(w);
    d.pill = std::make_unique<Layer>(s, false);
    d.pill->shadowRadius = d.look.rounded ? int(kHeight) / 2 : 0;
    d.pill->lightShadow = true;
    QFont font;
    font.setPixelSize(kFont);
    QString label = QString::fromStdWString(text);
    const int width = qMin(int(kWidest), QFontMetrics(font).horizontalAdvance(label) + int(2*kPadding));
    const auto position = [s,width](const std::optional<WindowInfo>& window) {
        auto pt = notePosition(window ? bounds(window->frame) : RECT{},window && here(*window),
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
        const auto window = lookup(h);
        if (!screen || (h && (!window || !here(*window) || screenOf(window) != screen))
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
