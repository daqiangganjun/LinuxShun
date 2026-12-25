#include "Desktop.h"
#include "Ui.h"
#include "Layout.h"
#include "Unsupported.h"
#include "break-idle.h"
#include <QDBusConnection>
#include <QDBusReply>
#include <QRadialGradient>
#include <map>
#include <QMouseEvent>
#include <QTimer>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
using namespace ws::plugins;
namespace brk {
namespace {
constexpr int kQuietEveryMs = 1000;
constexpr qint64 kEscHoldMs = 3000;
#include "breakChoices.inc"
template<size_t N> void swprintf_s(wchar_t (&out)[N],const wchar_t* format,qint64 a,qint64 b)
{
    std::swprintf(out,N,format,static_cast<long long>(a),static_cast<long long>(b));
}
#include "breakDuration.inc"
QRectF rectOf(RectF r) { return {r.left,r.top,r.width(),r.height()}; }
Rect rectOf(QRect r) { return {r.x(),r.y(),r.x()+r.width(),r.y()+r.height()}; }
QFont fontOf(int size)
{
    QFont font;
    font.setPixelSize(qMax(1,size));
    return font;
}
class Idle {
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    ext_idle_notifier_v1* notifier = nullptr;
    ext_idle_notification_v1* observer = nullptr;
    qint64 since = 0;
public:
    Idle()
    {
        auto* app = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!app) return;
        registry = wl_display_get_registry(app->display());
        static const wl_registry_listener globals {
            [](void* p, wl_registry* reg, uint32_t id, const char* name, uint32_t v) {
                auto& s = *static_cast<Idle*>(p);
                if (!strcmp(name,"wl_seat") && !s.seat)
                    s.seat = static_cast<wl_seat*>(wl_registry_bind(reg,id,&wl_seat_interface,1));
                if (!strcmp(name,"ext_idle_notifier_v1"))
                    s.notifier = static_cast<ext_idle_notifier_v1*>(wl_registry_bind(reg,id,&ext_idle_notifier_v1_interface,qMin(v,2u)));
            }, [](void*,wl_registry*,uint32_t){}};
        wl_registry_add_listener(registry,&globals,this);
        wl_display_roundtrip(app->display());
        if (!seat || !notifier) { unsupported("Wayland idle notifications"); return; }
        static constexpr ext_idle_notification_v1_listener events {
            [](void* p,auto*) { static_cast<Idle*>(p)->since = Core::now()-1000; },
            [](void* p,auto*) { static_cast<Idle*>(p)->since = 0; }};
        observer = ext_idle_notifier_v1_get_idle_notification(notifier,1000,seat);
        ext_idle_notification_v1_add_listener(observer,&events,this);
    }
    qint64 elapsed() const { return since ? Core::now()-since : 0; }
    ~Idle()
    {
        if (observer) ext_idle_notification_v1_destroy(observer);
        if (notifier) ext_idle_notifier_v1_destroy(notifier);
        if (seat) wl_seat_destroy(seat);
        if (registry) wl_registry_destroy(registry);
    }
};
using Buttons = std::vector<std::pair<int,std::wstring>>;
class Screen : public Layer {
public:
    Screen(QScreen* s, bool keys) : Layer(s,true,keys) {}
    std::vector<std::pair<QRectF,int>> hits;
    int hover = 0;
    void drawButtons(QPainter& p, const Buttons& labels, const std::vector<RectF>& layout,
                     bool rounded, QColor ink, QColor fill)
    {
        hits.clear();
        for (size_t i = 0; i < labels.size(); ++i) {
            auto r = rectOf(layout.at(i));
            auto id = labels[i].first;
            hits.emplace_back(p.transform().mapRect(r),id);
            QColor color = fill;
            if (hover == id) color.setAlpha(qMin(255,color.alpha()*2));
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(r,rounded ? r.height()/2 : 0,rounded ? r.height()/2 : 0);
            p.setPen(ink);
            p.drawText(r,Qt::AlignCenter,QString::fromStdWString(labels[i].second));
        }
    }
};
class Reminder final : public QObject {
    Q_OBJECT
    Core& m_core;
    Config m_config;
    State m_state;
    bool m_zh = true, m_light = true, m_locked = false, m_quiet = false, m_escDown = false;
    qint64 m_quietAt = -1000, m_tickedAt = 0, m_escSince = 0, lockedAt = 0;
    Look m_look;
    Idle idle;
    QTimer timer;
    std::unique_ptr<Screen> pill;
    std::map<QScreen*,std::unique_ptr<Screen>> screens;
    bool inhibited = false;
    qint64 idleMs() const { return idle.elapsed(); }
    bool quietTime()
    {
        auto request = QDBusMessage::createMethodCall(u"org.freedesktop.Notifications"_s,u"/org/freedesktop/Notifications"_s,
            u"org.freedesktop.DBus.Properties"_s,u"Get"_s);
        request << u"org.freedesktop.Notifications"_s << u"Inhibited"_s;
        request.setAutoStartService(false);
        QDBusReply<QDBusVariant> reply = QDBusConnection::sessionBus().call(request,QDBus::Block,100);
        inhibited = reply.isValid() && reply.value().variant().toBool();
        return desktop().fullScreen() || inhibited;
    }
    int notificationState() { return desktop().fullScreen(); }
    int focusAssist() { return inhibited; }
    bool displayKeptOn() { return desktop().fullScreen(); }
    std::vector<float> widths(const Buttons& buttons, int font) const
    {
        QFontMetrics fm(fontOf(font));
        std::vector<float> result;
        for (auto& [id,label] : buttons)
            result.push_back(fm.horizontalAdvance(QString::fromStdWString(label))+2*font);
        return result;
    }
    void showPill()
    {
#include "breakNotice.inc"
        auto* w = desktop().wm ? desktop().wm->activeWindow() : nullptr;
        auto* s = w ? qGuiApp->screenAt(w->geometry().center()) : nullptr;
        if (!s) s = qGuiApp->primaryScreen();
        if (!pill || pill->screen() != s) {
            pill = std::make_unique<Screen>(s,false);
            pill->installEventFilter(this);
        }
        auto label = QString::fromStdWString(text);
        auto layout = layoutPill(rectOf(s->availableGeometry()),96,QFontMetrics(fontOf(14)).horizontalAdvance(label),
                                 20,widths(buttons,13),m_look.rounded);
        pill->draw = [this,layout,label,buttons](QPainter& p) {
            // 画面四周留有余量，阴影照上游 break-plugin/Ui.cpp 自己画。
            const auto body = rectOf(layout.body);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0,0,0,m_light ? 10 : 18));
            for (int i = 4; i > 0; --i) {
                const double grow = std::min<double>(layout.margin, i * 1.5);
                p.drawRoundedRect(body.adjusted(-grow,-grow+2,grow,grow+2),layout.bodyRadius+grow,layout.bodyRadius+grow);
            }
            auto ink = QColor::fromRgba(m_look.ink ? m_look.ink : m_light ? 0xff222222 : 0xffffffff);
            p.setPen(QColor::fromRgba(m_look.edge ? m_look.edge : 0x30000000));
            p.setBrush(QColor::fromRgba(m_look.background ? m_look.background : m_light ? 0xffffffff : 0xff242424));
            p.drawRoundedRect(rectOf(layout.body),layout.bodyRadius,layout.bodyRadius);
            p.setPen(ink);
            p.setFont(fontOf(14));
            p.drawText(QRectF(layout.textX,layout.textY,layout.textWidth,20),Qt::AlignVCenter,label);
            p.setFont(fontOf(13));
            pill->drawButtons(p,buttons,layout.buttons,m_look.rounded,ink,
                QColor::fromRgba(m_look.button ? m_look.button : m_light ? 0x16000000 : 0x30ffffff));
        };
        pill->place({layout.pos.x,layout.pos.y,layout.surfaceWidth,layout.surfaceHeight});
    }
    void paint(Screen& screen, QPainter& p)
    {
        const auto& st = m_state;
        bool zh = m_zh;
#include "breakScreen.inc"
        auto mon = rectOf(QRect(QPoint(),screen.size()));
        auto frame = layoutBreakScreen(mon,96);
        auto scale = frame.scale;
        auto layout = layoutBreakButtons(frame.width,scale,widths(buttons,int(15*scale)));
        frame = layoutBreakScreen(mon,96,layout.bottomNeeded);
        p.fillRect(QRect(QPoint(),screen.size()),QColor(18,20,24,240));
        p.translate(frame.pos.x+frame.ex,frame.pos.y+frame.ey);
        QRadialGradient shade(frame.width/2.,frame.height/2.,frame.width*.65);
        shade.setColorAt(0,QColor(18,20,24,255));
        shade.setColorAt(.52,QColor(18,20,24,240));
        shade.setColorAt(1,QColor(18,20,24,0));
        p.fillRect(-frame.ex,-frame.ey,frame.surfaceWidth,frame.surfaceHeight,shade);
        auto line = [&](const std::wstring& text,int size,float top,int alpha) {
            p.setFont(fontOf(qRound(size*scale)));
            p.setPen(QColor(255,255,255,alpha));
            p.drawText(QRectF(0,top,frame.width,size*1.5*scale),Qt::AlignCenter,QString::fromStdWString(text));
        };
        line(title,30,24*scale,255);
        line(tip,17,76*scale,192);
        line(countdown(st.breakLeftMs),80,132*scale,255);
        auto bar = [&](int width,float top,double fraction) {
            QRectF track((frame.width-width*scale)/2,top,width*scale,qMax(1.f,2*scale));
            p.fillRect(track,QColor(255,255,255,46));
            track.setWidth(track.width()*std::clamp(fraction,0.,1.));
            p.fillRect(track,QColor(255,255,255,184));
        };
        bar(240,250*scale,1.-double(st.breakLeftMs)/std::max<int64_t>(1,st.breakLengthMs));
        p.setFont(fontOf(qRound(15*scale)));
        screen.drawButtons(p,buttons,layout.buttons,m_look.rounded,Qt::white,QColor(255,255,255,36));
        line(hint,13,layout.hintTop,128);
        if (st.strict && m_escDown) bar(160,layout.hintTop+28*scale,double(Core::now()-m_escSince)/kEscHoldMs);
    }
    bool eventFilter(QObject* obj, QEvent* event) override
    {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (!key->isAutoRepeat() && key->key() == Qt::Key_Escape) {
                m_escDown = event->type() == QEvent::KeyPress;
                if (m_escDown) {
                    m_escSince = Core::now();
                    if (!m_state.strict) QTimer::singleShot(0,this,[this]{ choose(kSkip); });
                }
                timer.setInterval(m_escDown ? 32 : 250);
            }
            return true;
        }
        if (event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            auto& view = *static_cast<Screen*>(obj);
            int choice = 0;
            for (auto& [rect,id] : view.hits) if (rect.contains(mouse->position())) choice = id;
            if (choice != view.hover) { view.hover = choice; view.update(); }
            if (choice && mouse->button() == Qt::LeftButton) QTimer::singleShot(0,this,[this,choice]{ choose(choice); });
        }
        return false;
    }
#include "breakActions.inc"
private slots:
    void locked(bool on)
    {
        if (on == m_locked) return;
        m_locked = on;
        if (on) lockedAt = Core::now();
        else restartIfAway(lockedAt);
        tick();
    }
public:
    explicit Reminder(Core& c) : m_core(c)
    {
        desktop();
        auto bus = QDBusConnection::sessionBus();
        const auto saver = u"org.freedesktop.ScreenSaver"_s;
        bus.connect(saver,u"/ScreenSaver"_s,saver,u"ActiveChanged"_s,this,SLOT(locked(bool)));
        auto msg = QDBusMessage::createMethodCall(saver,u"/ScreenSaver"_s,saver,u"GetActive"_s);
        QDBusReply<bool> active = bus.call(msg,QDBus::Block,300);
        m_locked = active.value();
        connect(qGuiApp,&QGuiApplication::screenRemoved,this,[this](QScreen* s){ screens.erase(s); pill.reset(); });
        connect(&timer,&QTimer::timeout,this,&Reminder::tick);
        timer.start(250);
        tick();
    }
    void tick()
    {
#include "breakTick.inc"
        const bool repaint = m_escDown || m_state.next != st.next || m_state.strict != st.strict
            || (m_state.breakLeftMs+999)/1000 != (st.breakLeftMs+999)/1000;
        m_state = st;
        if (st.notice && !m_locked) showPill();
        else pill.reset();
        if (st.phase != Phase::OnBreak || m_locked) {
            screens.clear();
            m_escDown = false;
            timer.setInterval(250);
            return;
        }
        if (m_escDown && st.strict && now-m_escSince >= kEscHoldMs) {
            m_escDown = false;
            leaveStrict();
            return;
        }
        for (auto* s : qGuiApp->screens()) {
            auto& view = screens[s];
            if (!view) {
                view = std::make_unique<Screen>(s,true);
                view->installEventFilter(this);
                view->draw = [this,v=view.get()](QPainter& p) { paint(*v,p); };
            }
            if (!view->isVisible() || view->size() != s->size()) view->place(s->geometry());
            else if (repaint) view->update();
        }
    }
};
}
void Ui::start() { m_window = new Reminder(m_core); }
void Ui::stop() { delete static_cast<Reminder*>(std::exchange(m_window,nullptr)); }
void Ui::wake() { if (m_window) static_cast<Reminder*>(m_window)->tick(); }
}
#include "Break.moc"
