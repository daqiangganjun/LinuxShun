// 没有 layer-shell 时的退路：普通窗口。能显示、能输入、失焦收起；
// 位置和层级由桌面决定，拿不到焦点时保持显示。
#include "../Overlays.h"

#include <QGuiApplication>
#include <QHash>
#include <QPointer>
#include <QQuickWindow>
#include <QScreen>

#include <optional>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
// 停用时用的也是它：浮动窗口至少得是能用的普通窗口。
class XdgOverlays final : public Overlays {
public:
    explicit XdgOverlays(std::optional<Support> disabled = {}) : m_disabled(std::move(disabled)) {}
    const char* name() const override { return m_disabled ? "none" : "xdg"; }
    Support support() const override { return m_disabled.value_or(Support {State::Ready, "ok", {}}); }
    quint32 features() const override { return PassThrough; }

    Role role(QWindow* window) const override
    {
        const auto known = m_roles.constFind(window);
        return known == m_roles.cend() ? Role {} : *known;
    }
    void apply(QWindow* window, QScreen* screen, const Role& role) override
    {
        if (!m_roles.contains(window)) {
            connect(window, &QObject::destroyed, this, [this, window] { m_roles.remove(window); });
            // 映射前的全屏请求会丢（GNOME 会把屏幕大小的新窗口改成最大化），显示出来后再要一次。
            connect(window, &QWindow::visibleChanged, this, [this, window](bool on) {
                if (on && covers(window))
                    QMetaObject::invokeMethod(window, [window] {
                        window->setWindowStates(Qt::WindowNoState);
                        window->setWindowStates(Qt::WindowFullScreen);
                        window->requestActivate();
                    }, Qt::QueuedConnection);
            });
        }
        m_roles.insert(window, role);
        if (screen) window->setScreen(screen);
        window->setFlag(Qt::WindowStaysOnTopHint, role.level >= Role::Top);
        window->setFlag(Qt::WindowTransparentForInput, role.passThrough);
        auto* shown = window->screen();
        // 合成器不让普通窗口自己摆位置，铺满整屏只能走全屏。穿透的装饰层做不到，保持普通窗口。
        if (shown && covers(window)) {
            window->setGeometry(shown->geometry());
            window->setWindowStates(Qt::WindowFullScreen);
        } else {
            if (role.size.isValid() && !role.size.isEmpty()) window->resize(role.size);
            if (shown && role.anchors) window->setPosition(shown->geometry().topLeft() + role.offset);
        }
    }
    QPoint offset(QWindow* window) const override { return role(window).offset; }
    void takeFocus(QQuickWindow* window, const QString&, std::function<void(bool)> done) override
    {
        if (!window) return;
        // 只有真正拿到过焦点的窗口，之后失焦才收起。
        if (!window->property("focusTracked").toBool()) {
            window->setProperty("focusTracked", true);
            connect(window, &QWindow::activeChanged, this, [this, window = QPointer(window)] {
                if (window && window->isActive()) focusActivated(window);
            });
            connect(window, &QWindow::visibleChanged, this, [this, window = QPointer(window)](bool on) {
                if (window && !on) focusHidden(window);
            });
        }
        if (done)
            connect(window, &QQuickWindow::frameSwapped, window, [done = std::move(done)] { done(true); },
                Qt::ConnectionType(Qt::SingleShotConnection | Qt::QueuedConnection));
        window->requestActivate();
        window->update();
    }
    void dropFocus(QQuickWindow*) override {}
    void focusHidden(QQuickWindow* window) override { window->setProperty("receivedFocus", false); }
    void focusActivated(QQuickWindow* window) override
    {
        if (window && window->isVisible() && window->isActive()) window->setProperty("receivedFocus", true);
    }
    quint64 focusLosing(QQuickWindow* window) const override
    {
        return window && window->isVisible() && !window->isActive() && window->property("receivedFocus").toBool() ? 1 : 0;
    }
    QScreen* activeScreen() const override { return QGuiApplication::primaryScreen(); }
    QRect workArea(QScreen* screen) const override { return screen ? screen->availableGeometry() : QRect(); }
private:
    bool covers(const QWindow* window) const
    {
        const auto known = role(const_cast<QWindow*>(window));
        return known.anchors == (Qt::LeftEdge | Qt::RightEdge | Qt::TopEdge | Qt::BottomEdge)
            && known.level == Role::Overlay && !known.passThrough;
    }
    const std::optional<Support> m_disabled;
    QHash<const QWindow*, Role> m_roles;
};
}
std::unique_ptr<Overlays> makeXdgOverlays() { return std::make_unique<XdgOverlays>(); }
std::unique_ptr<Overlays> makeDisabledOverlays(Support why) { return std::make_unique<XdgOverlays>(std::move(why)); }
}
