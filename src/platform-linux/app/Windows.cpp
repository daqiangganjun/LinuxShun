#include "Desktop.h"
#include "LayerFocus.h"
#include "../ActiveOutput.h"
#include "../WorkArea.h"
#include "../integration/Bridge.h"
#include "platform/Paster.h"
#include <qpa/qplatformscreen.h>
#include <QQuickItem>
#include <QStyleHints>
#include <private/qhighdpiscaling_p.h>
#include "FileDropTarget.h"
#include "OpeningKeys.h"
#include "Placement.h"
#include "PopupReveal.h"
#include "WindowFrame.h"
#include "platform/WindowEffects.h"
#include "Unsupported.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>
#include <chrono>

namespace ws {
using desktop::Role;
static desktop::Overlays& overlays() { return desktop::get<desktop::Overlays>(); }
static desktop::DragTracking& dragging()
{
    // 普通窗口由系统移动，没有跟随可做。
    static struct Idle final : desktop::DragTracking {
        void prepare() override {}
        void follow(QWindow*, QPointF, std::function<void()>) override {}
        bool following(const QWindow*) const override { return false; }
        std::optional<QPointF> travel() const override { return std::nullopt; }
        QPointF pointer() const override { return {}; }
        void stop() override {}
    } idle;
    auto* tracking = overlays().drag();
    return tracking ? *tracking : idle;
}
static void moveLayer(QWindow* window, QPoint to);

// Qt Quick 的悬停、按下和抓取留在隐藏的窗口里，补发离开和取消。
static void forgetPointer(QWindow* window)
{
    auto* quick = qobject_cast<QQuickWindow*>(window);
    if (!quick) return;
    QMetaObject::invokeMethod(quick, [quick = QPointer(quick)] {
        if (!quick) return;
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(quick, &leave);
        if (auto* grabber = quick->mouseGrabberItem()) grabber->ungrabMouse();
    }, Qt::QueuedConnection);
}

WindowFrame::WindowFrame(bool own, QObject* parent) : QObject(parent), m_ownFrame(own)
{
    setProperty("dragAvailable", QGuiApplication::platformName() == QStringLiteral("wayland"));
}
WindowFrame::~WindowFrame() = default;

void WindowFrame::setWindow(QWindow* window)
{
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (window)
        window->installEventFilter(this);
}

bool WindowFrame::eventFilter(QObject* watched, QEvent* event)
{
    auto* mouse = dynamic_cast<QMouseEvent*>(event);
    if (m_window && watched == m_window && (event->type() == QEvent::Leave || event->type() == QEvent::Hide)) {
        if (event->type() == QEvent::Hide) {
            // 收起时收不到离开和松开：不复位的话下次打开仍显示悬停、提示和按下状态。
            forgetPointer(static_cast<QWindow*>(m_window.data()));
            m_handleButton = Qt::NoButton;
        }
        if (m_pointer != QPointF(-1, -1)) {
            m_pointer = {-1, -1};
            emit pointerChanged();
        }
        return false;
    }
    if (!mouse || !m_window || watched != m_window) return false;
    if (m_window->property("layerWindow").toBool() || m_window->property("previewLayer").toBool()) dragging().prepare();
    const auto point = mouse->position();
    // 预览窗口也是 layer surface，系统移动对它无效，只改边距。
    const bool preview = m_window->property("previewLayer").toBool();
    if (preview && m_window->property("dragPoint").isValid()
        && (mouse->type() == QEvent::MouseMove || mouse->type() == QEvent::MouseButtonRelease)) {
        const auto press = m_window->property("dragPoint").toPointF();
        if (!dragging().following(m_window)) {
            dragging().follow(m_window, QHighDpi::toNativeLocalPosition(press, m_window.data()),
                [window = m_window, origin = overlays().offset(m_window)] {
                    const auto travel = dragging().travel();
                    if (!window || !travel) return;
                    moveLayer(window, origin + travel->toPoint());
                });
        }
        if (mouse->type() == QEvent::MouseButtonRelease) {
            dragging().stop();
            m_window->setProperty("dragPoint", {});
        }
        return true;
    }
    if (mouse->type() == QEvent::MouseMove) {
        m_pointer = point;
        emit pointerChanged();
        return false;
    }
    if (mouse->type() == QEvent::MouseButtonRelease) {
        if (m_browserNavigation && mouse->button() == Qt::BackButton) { emit navigateBack(); return true; }
        if (m_browserNavigation && mouse->button() == Qt::ForwardButton) { emit navigateForward(); return true; }
        if (mouse->button() == m_handleButton && m_handleButton != Qt::NoButton) {
            m_handleButton = Qt::NoButton;
            // 拖动过就放行，Placement 要靠这次松开保存位置。
            if (m_window->property("moved").toBool()) return false;
            m_window->setProperty("dragPoint", {});
            emit handleClicked(mouse->button());
            return true;
        }
        return false;
    }
    if (mouse->type() != QEvent::MouseButtonPress && mouse->type() != QEvent::MouseButtonDblClick) return false;
    const auto hits = [&](const auto& items) {
        return std::ranges::any_of(items, [&](const QPointer<QQuickItem>& item) {
            return item && item->isVisible() && item->window() == m_window && item->contains(item->mapFromScene(point));
        });
    };
    if (hits(m_popups)) return false;
    if (m_ownFrame && !m_fixedSize && mouse->button() == Qt::LeftButton && m_window->visibility() != QWindow::Maximized) {
        Qt::Edges edges;
        if (point.x() < 5) edges |= Qt::LeftEdge;
        if (point.y() < 5) edges |= Qt::TopEdge;
        if (point.x() >= m_window->width()-5) edges |= Qt::RightEdge;
        if (point.y() >= m_window->height()-5) edges |= Qt::BottomEdge;
        if (edges && m_window->startSystemResize(edges)) {
            m_window->setProperty("userResize",true);
            return true;
        }
    }
    if (hits(m_controls) || (!hits(m_dragAreas) && !hits(m_dragHandles))) return false;
    m_window->setProperty("moved", false);
    const bool handle = hits(m_handles);
    if (handle) m_handleButton = mouse->button();
    if (mouse->button() != Qt::LeftButton) return handle;
    if (mouse->type() == QEvent::MouseButtonDblClick) {
        if (m_ownFrame && !m_fixedSize) {
            if (m_window->visibility() == QWindow::Maximized) m_window->showNormal();
            else m_window->showMaximized();
        } else emit doubleClicked();
        return true;
    }
    if (!preview && !m_window->property("layerWindow").toBool()) return m_window->startSystemMove();
    m_window->setProperty("dragPoint", point);
    return true;
}

void WindowFrame::addDragArea(QQuickItem* item) { if (item && !m_dragAreas.contains(item)) m_dragAreas.append(item); }
void WindowFrame::addControl(QQuickItem* item) { if (item && !m_controls.contains(item)) m_controls.append(item); }
void WindowFrame::addPopup(QQuickItem* item) { if (item && !m_popups.contains(item)) m_popups.append(item); }
void WindowFrame::addHandle(QQuickItem* item) { if (item && !m_handles.contains(item)) m_handles.append(item); }
void WindowFrame::setResizable(bool value) { m_resizable = value; }
void WindowFrame::setFixedSize(bool value) { m_fixedSize = value; }
qreal WindowFrame::resizeMargin(qreal scale) const { return m_resizable ? 6 / scale : 0; }
QRect WindowFrame::availableArea(QQuickItem* item) const
{
    auto* screen = item && item->window() ? item->window()->screen() : QGuiApplication::primaryScreen();
    return workarea::relative(screen);
}

void WindowFrame::afterNextFrame()
{
    if (auto* quick = qobject_cast<QQuickWindow*>(m_window.data())) {
        connect(quick, &QQuickWindow::frameSwapped, this, &WindowFrame::frameShown, Qt::SingleShotConnection);
        quick->update();
    }
}

void WindowFrame::setBrowserNavigation(bool on)
{
    if (m_browserNavigation != on) { m_browserNavigation = on; emit browserNavigationChanged(); }
}

Placement::Placement(QString stateFile, QString group, QObject* parent)
    : QObject(parent), m_stateFile(std::move(stateFile)), m_group(std::move(group)), m_anchor(0.5, 0.2)
{
    using namespace Qt::StringLiterals;
    m_room = QGuiApplication::primaryScreen()->availableGeometry().height();
#include "panelState.inc"
    m_displaySettle.setSingleShot(true);
    connect(&m_displaySettle, &QTimer::timeout, this, [this] {
        if (m_panel && m_window && m_window->isVisible() && !m_windowSizing)
            placePanelOn(m_window->screen());
    });
    if (m_group == u"Clipboard") {
        m_anchor = ini::Store::of(m_stateFile).value(QStringLiteral("Clipboard/Anchor"),m_anchor).toPointF();
        m_draggedAnchor = m_anchor;
    }
}
Placement::~Placement() = default;
void Placement::setWindow(QWindow* window)
{
    if (m_window) m_window->removeEventFilter(this);
    m_window = window;
    if (window) window->installEventFilter(this);
}

// 搜索窗口以工作区为原点。剪贴板窗口以整屏为原点，贴着搜索框打开时跟它一致。拖动和摆放必须用同一个区域，否则会逐次偏移。
static bool inWorkArea(const QString& group, const QWindow* window)
{
    return group == u"Launcher" || window->property("inWorkArea").toBool();
}
static QRect areaFor(const QString& group, const QWindow* window, QScreen* screen)
{
    return inWorkArea(group, window) ? workarea::relative(screen) : screen->availableGeometry();
}

// 窗口挂在哪块屏上。拖出本屏时 Qt 会把 screen() 换成邻屏，边距却仍相对原来的输出。
static void positionWindow(QWindow* window, QScreen* screen, const QRect& rect);

static QScreen* outputOf(QWindow* window)
{
    const auto name = window->property("outputName").toString();
    for (auto* screen : QGuiApplication::screens())
        if (screen->name() == name) return screen;
    return window->screen();
}

bool Placement::eventFilter(QObject* watched, QEvent* event)
{
    using namespace Qt::StringLiterals;
    auto* mouse = dynamic_cast<QMouseEvent*>(event);
    if (watched == m_window && m_window) {
        if (event->type() == QEvent::Hide) {
            // 拖动中被收起时收不到松开，不清掉会挡住以后的摆放。
            m_window->setProperty("dragPoint", {});
            m_window->setProperty("moved", false);
            if (std::exchange(m_sizing, false)) emit sizingChanged();
            if (std::exchange(m_windowSizing, false)) emit windowSizingChanged();
            dragging().stop();
        }
        if (event->type() == QEvent::DevicePixelRatioChange)
            QTimer::singleShot(0, this, [this] { if (m_window) placeOn(outputOf(m_window)); });
        if (event->type() == QEvent::Resize && m_panel && !m_windowSizing && m_window->screen()) {
            // 合成器可能刚确认切换形态前的尺寸，不能把它当作用户调整。
            const auto expected = m_panelFilled ? workarea::relative(m_window->screen()) : panelRect(m_window->screen());
            if (m_window->size() != expected.size()) m_displaySettle.start(0);
        }
    }
    if (watched != m_window || !mouse || !m_window->property("layerWindow").toBool()) return false;
    const auto point = mouse->position();
    const bool panel = m_panel;
    if (panel && !m_panelFilled && mouse->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
        Qt::Edges edges;
        if (point.x() < 5) edges |= Qt::LeftEdge;
        if (point.x() >= m_window->width()-5) edges |= Qt::RightEdge;
        if (point.y() < 5) edges |= Qt::TopEdge;
        if (point.y() >= m_window->height()-5) edges |= Qt::BottomEdge;
        if (edges) {
            m_windowSizing = true;
            m_window->setProperty("panelEdges", int(edges));
            m_moveStart = m_place;
            m_resizeStart = m_window->size();
            m_grab = point.toPoint();
            emit windowSizingChanged();
            return true;
        }
    }
    if (mouse->button() == Qt::LeftButton && mouse->type() == QEvent::MouseButtonPress && !panel
        && m_defaultWidth && (point.x() < 5 || point.x() >= m_window->width()-5)) {
        m_sizing = true;
        m_window->setProperty("sizePoint", point);
        m_window->setProperty("sizeWidth", m_window->width());
        emit sizingChanged();
        return true;
    }
    if (mouse->button() == Qt::LeftButton && mouse->type() == QEvent::MouseButtonDblClick && !panel
        && m_defaultWidth && (point.x() < 5 || point.x() >= m_window->width()-5)) {
        resetWidth();
        return true;
    }
    const auto start = m_window->property("dragPoint");
    const bool resizing = panel && m_windowSizing;
    if (!start.isValid() && !m_sizing && !resizing) return false;

    // delta 是指针按下以来的全局位移。有相对指针时它与窗口位置无关；否则由窗口内坐标推算，origin 取当前位置。
    const auto drag = [this](QPointF delta, QPointF local, bool relative) {
        const bool panel = m_panel;
        if (panel && m_windowSizing) {
            const auto area = workarea::relative(outputOf(m_window));
            const auto edges = Qt::Edges::fromInt(m_window->property("panelEdges").toInt());
            const auto moved = relative ? delta.toPoint() : local.toPoint() + m_place - m_moveStart - m_grab;
            auto rect = QRect(m_moveStart, m_resizeStart);
            const auto minimum = m_window->minimumSize().boundedTo(area.size());
            if (edges & Qt::LeftEdge) rect.setLeft(qBound(area.left(),rect.left()+moved.x(),rect.right()-minimum.width()+1));
            if (edges & Qt::RightEdge) rect.setRight(qBound(rect.left()+minimum.width()-1,rect.right()+moved.x(),area.right()));
            if (edges & Qt::TopEdge) rect.setTop(qBound(area.top(),rect.top()+moved.y(),rect.bottom()-minimum.height()+1));
            if (edges & Qt::BottomEdge) rect.setBottom(qBound(rect.top()+minimum.height()-1,rect.bottom()+moved.y(),area.bottom()));
            m_panelSize = rect.size();
            m_panelAnchor = {(rect.x()-area.x()+rect.width()/2.)/area.width(), double(rect.y()-area.y())/area.height()};
            placePanelOn(outputOf(m_window));
            return;
        }
        auto* screen = outputOf(m_window);
        const auto area = areaFor(m_group, m_window, screen);
        if (m_sizing) {
            const auto press = m_window->property("sizePoint").toPointF();
            const int side = press.x() < 5 ? -1 : 1;
            const double width = relative ? m_window->property("sizeWidth").toInt() + side*2*delta.x()
                : qAbs(local.x()*2 - m_window->width());
            m_wantedWidth = qBound(m_minWidth, qRound(width), qMax(m_minWidth, area.width()-16));
            placeOn(screen);
            return;
        }
        if (panel && m_panelFilled) return;
        if (!m_window->property("moved").toBool() && delta.manhattanLength() < qApp->styleHints()->startDragDistance()) return;
        const auto current = QHighDpi::fromNativeLocalPosition(overlays().offset(m_window), m_window.data())
            + screen->geometry().topLeft() - area.topLeft();
        if (!m_window->property("moved").toBool()) m_window->setProperty("dragOrigin", current);
        m_window->setProperty("moved", true);
        const QPointF to = (relative ? m_window->property("dragOrigin").toPointF() : QPointF(current)) + delta;
        auto& anchor = panel ? m_panelAnchor : m_anchor;
        const int width = m_group == u"Clipboard" && m_anchorWidth ? m_anchorWidth : m_window->width();
        double centre = to.x() + width/2.;
        if (qAbs(centre - area.width()/2.) <= 12) centre = area.width()/2.;
        anchor = {centre / area.width(), to.y() / area.height()};
        // 拖动中不限制在本屏之内，窗口才能跟着指针到另一块屏；松手时再收回来。
        const QPoint at(qRound(centre - width/2.), qRound(to.y()));
        if (panel) m_place = area.topLeft() + at;
        positionWindow(m_window, screen, QRect(area.topLeft() + at, m_window->size()));
    };
    const auto pointerDelta = [this]() -> std::optional<QPointF> {
        const auto travel = dragging().travel();
        if (!travel) return std::nullopt;
        return QHighDpi::fromNativeLocalPosition(*travel, m_window.data());
    };

    if (mouse->type() == QEvent::MouseButtonRelease || !mouse->buttons().testFlag(Qt::LeftButton)) {
        const bool moved = m_window->property("moved").toBool();
        // 与最后一段位移同批到达的松开，会让那段位移来不及应用。
        if (moved || m_sizing || resizing)
            if (const auto delta = pointerDelta()) drag(*delta, point, true);
        const bool relative = pointerDelta().has_value();
        const auto cursor = dragging().pointer();
        dragging().stop();
        m_window->setProperty("dragPoint", {});
        m_window->setProperty("moved", false);
        auto& state = ini::Store::of(m_stateFile);
        if (resizing) {
            m_windowSizing = false;
            emit windowSizingChanged();
            savePanel();
            return true;
        }
        if (m_sizing) {
            m_sizing = false;
            state.setValue(m_group + u"/Width"_s, m_wantedWidth);
            emit sizingChanged();
            return true;
        }
        if (!moved) return false;
        auto* home = outputOf(m_window);
        auto* target = home;
        if (relative) {
            for (auto* screen : QGuiApplication::screens()) {
                if (screen->handle()->geometry().contains(cursor.toPoint())) target = screen;
            }
        }
        auto& anchor = panel ? m_panelAnchor : m_anchor;
        if (target != home) {
            const auto from = areaFor(m_group, m_window, home), area = areaFor(m_group, m_window, target);
            const QPointF at = QPointF(from.topLeft()) + QPointF(anchor.x()*from.width(), anchor.y()*from.height()) - area.topLeft();
            anchor = {at.x() / area.width(), at.y() / area.height()};
        }
        anchor = {qBound(0., anchor.x(), 1.), qBound(0., anchor.y(), 1.)};
        const bool visible = m_window->isVisible();
        if (target != home) {
            // 已映射的 layer surface 不能更换输出，先解除映射。
            m_window->hide();
        }
        if (panel) placePanelOn(target);
        else placeOn(target);
        if (target != home && visible) {
            auto* quick = static_cast<QQuickWindow*>(m_window.data());
            layerfocus::acquire(quick);
            quick->show();
            layerfocus::acquire(quick);
        }
        if (panel) {
            savePanel();
            saveDraggedPosition();
        } else {
            m_draggedAnchor = m_anchor;
            state.setValue(m_group + u"/Anchor"_s, m_anchor);
        }
        emit userMoved();
        return false;
    }
    if (mouse->type() != QEvent::MouseMove) return false;
    const auto press = m_sizing ? m_window->property("sizePoint").toPointF() : resizing ? QPointF(m_grab) : start.toPointF();
    if (!dragging().following(m_window)) {
        dragging().follow(m_window, QHighDpi::toNativeLocalPosition(press, m_window.data()),
            [self = QPointer<Placement>(this), drag, pointerDelta] {
                if (!self || !self->m_window) return;
                if (const auto delta = pointerDelta()) drag(*delta, {}, true);
            });
    }
    if (!pointerDelta()) drag(point - press, point, false);
    return true;
}
int Placement::fitHeight(int height, bool) { return qMin(height, m_room); }
double Placement::nextFrameTime()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
int Placement::roomRight() const
{
    if (!m_window) return 0;
    if (m_group == u"Clipboard" && m_window->property("layerWindow").toBool()) {
        const auto x = QHighDpi::fromNativeLocalPosition(QPoint(overlays().offset(m_window).x(),0),m_window.data()).x();
        const auto screen = m_window->screen();
        return screen->availableGeometry().right()+1-screen->geometry().left()-x-m_anchorWidth;
    }
    return m_window->screen()->availableGeometry().right() - m_window->geometry().right();
}
void Placement::centerOnScreen()
{
    if (!m_window) return;
    if (!m_window->property("layerWindow").toBool()) {
        m_window->setPosition(m_window->screen()->availableGeometry().center() - QRect({}, m_window->size()).center());
        return;
    }
    if (m_panel && m_panelFilled) return;
    auto& anchor = m_panel ? m_panelAnchor : m_anchor;
    anchor = {0.5, 0.5 - 0.5 * m_window->height() / areaFor(m_group, m_window, m_window->screen()).height()};
    placeOn(m_window->screen());
    if (m_panel) savePanel();
}
void Placement::moveHome()
{
    if (m_panel) return;
    m_anchor = {0.5, 0.2};
    if (m_window) placeOn(m_window->screen());
}
void Placement::togglePanelFill()
{
    if (!m_window || !m_panel || m_moving || m_sizing || m_windowSizing) return;
    setPanelFilled(!m_panelFilled, true);
    placePanelOn(m_window->screen());
}
void Placement::resetWidth()
{
    m_wantedWidth = m_defaultWidth;
    ini::Store::of(m_stateFile).setValue(m_group + QStringLiteral("/Width"), m_wantedWidth);
    if (m_window) placeOn(m_window->screen());
    emit widthReset();
}
void Placement::restoreDraggedPosition()
{
    if (m_panel) m_panelAnchor = m_draggedPanelAnchor;
    else m_anchor = m_draggedAnchor;
    if (m_window) placeOn(m_window->screen());
    if (m_panel) savePanel();
}

PopupReveal::PopupReveal(QObject* parent) : QObject(parent) {}
PopupReveal::~PopupReveal() = default;
void PopupReveal::show()
{
    if (!m_window) return;
    auto* parent = m_window->transientParent();
    if (m_window->property("entries").isValid() && QGuiApplication::platformName()==u"wayland") {
        if (auto* host=m_window->property("layerOwner").value<QWindow*>()) parent=host;
        if (!parent) parent=qApp->focusWindow();
        if (parent && parent->property("layerWindow").toBool()) {
            m_window->setTransientParent(nullptr);
            auto owner=overlays().role(parent);
            const auto origin=owner.offset;
            if (owner.level==Role::Overlay) {
                owner.level=Role::Top;
                overlays().apply(parent,nullptr,owner);
                parent->requestUpdate();
                m_window->setProperty("restoreOwner",true);
                if (!m_window->property("tracksOwner").toBool()) {
                    m_window->setProperty("tracksOwner",true);
                    connect(m_window,&QWindow::visibleChanged,parent,[parent,popup=m_window.data()](bool visible){
                        if (!visible && popup->property("restoreOwner").toBool()) {
                            popup->setProperty("restoreOwner",false);
                            auto role=overlays().role(parent);
                            role.level=Role::Overlay;
                            overlays().apply(parent,nullptr,role);
                            parent->requestUpdate();
                        }
                    });
                }
            }
            // 边距的原点由独占区决定，菜单须与所属窗口一致，否则左侧或顶部有面板时会错开。
            const bool inWork=owner.reserve==0;
            const auto area=QHighDpi::toNativePixels(inWork ? workarea::relative(parent->screen()).size() : parent->screen()->size(),parent);
            const auto size=QHighDpi::toNativePixels(m_window->size(),parent);
            const auto offset=QHighDpi::toNativeLocalPosition(m_window->position()-parent->position(),parent);
            auto role=overlays().role(m_window);
            role.level=Role::Overlay;
            role.anchors=Qt::TopEdge|Qt::LeftEdge;
            role.keys=Role::None;
            role.activate=false;
            role.reserve=owner.reserve;
            role.size=size;
            role.offset={qBound(0,origin.x()+offset.x(),qMax(0,area.width()-size.width())),
                qBound(0,origin.y()+offset.y(),qMax(0,area.height()-size.height()))};
            overlays().apply(m_window,parent->screen(),role);
        }
    } else if (parent && parent->property("layerWindow").toBool() && m_window->objectName() == u"seasonalThemePrompt") {
        auto role=overlays().role(m_window);
        role.keys=Role::None;
        role.activate=false;
        role.level=Role::Overlay;
        role.anchors=Qt::TopEdge|Qt::LeftEdge;
        role.reserve=overlays().role(parent).reserve;
        overlays().apply(m_window,nullptr,role);
        const auto anchor = [popup=QPointer(m_window.data()),owner=QPointer(parent)] {
            if (!owner || !popup) return;
            const auto origin = overlays().offset(owner);
            auto offset = QHighDpi::toNativeLocalPosition(QPoint((owner->width()-popup->width())/2, -popup->height()-10),owner.data());
            if (origin.y()+offset.y()<0) offset.setY(QHighDpi::toNativePixels(owner->height()+10,owner.data()));
            auto role = overlays().role(popup);
            role.size = QHighDpi::toNativePixels(popup->size(),owner.data());
            role.offset = {qMax(0,origin.x()+offset.x()),origin.y()+offset.y()};
            overlays().apply(popup,owner->screen(),role);
        };
        if (!m_window->property("tracksLauncher").toBool()) {
            m_window->setProperty("tracksLauncher",true);
            auto* popup=m_window.data();
            overlays().followMoves(parent,popup,anchor);
            connect(parent,&QWindow::screenChanged,popup,anchor);
            connect(parent,&QWindow::widthChanged,popup,anchor);
            connect(parent,&QWindow::heightChanged,popup,anchor);
            connect(popup,&QWindow::widthChanged,popup,anchor);
            connect(popup,&QWindow::heightChanged,popup,anchor);
        }
        anchor();
        QTimer::singleShot(0,m_window.data(),anchor);
    }
    m_window->show();
}
void PopupReveal::prewarm() { unsupported("PopupReveal::prewarm"); }

namespace {
class KeyObserver final : public QObject {
public:
    explicit KeyObserver(OpeningKeys* owner) : QObject(owner), keys(owner) {}
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == keys->window() && keys->active()) {
            if (event->type() == QEvent::InputMethod) emit keys->typed();
            if (event->type() == QEvent::KeyPress) {
                auto* key = static_cast<QKeyEvent*>(event);
                if (!key->isAutoRepeat() && key->key() != keys->trigger()) emit keys->typed();
            }
        }
        return false;
    }
private:
    OpeningKeys* keys;
};
}
OpeningKeys::OpeningKeys(QObject* parent) : QObject(parent)
{
    new KeyObserver(this);
}
OpeningKeys::~OpeningKeys() = default;
bool OpeningKeys::nativeEventFilter(const QByteArray&, void*, qintptr*) { unsupported("OpeningKeys::nativeEventFilter"); return false; }
FileDropTarget::FileDropTarget(QObject* parent) : QObject(parent) { unsupported("FileDropTarget::FileDropTarget"); }
FileDropTarget::~FileDropTarget() = default;
bool FileDropTarget::linksSupported() const { return false; }
bool FileDropTarget::nativeEventFilter(const QByteArray&, void*, qintptr*) { unsupported("FileDropTarget::nativeEventFilter"); return false; }

namespace win {
// Wayland 窗口提交第一帧后才出现，没有系统边框，也不允许抢焦点。这几项天然满足。
void setCloaked(QWindow*, bool) {}
void setDarkFrame(QWindow*, bool) {}
void keepDarkFrameOnShow(QWindow*) {}
void expectActivation(QWindow*) {}
void showInItsState(QWindow* window) { window->show(); }
Front bringToFront(QWindow* window, ShellFlyout)
{
    window->requestActivate();
    return Front::Direct;
}
bool backdropSupported() { return false; }
bool materialsEnabled() { return false; }
bool energySaverOn() { unsupported("win::energySaverOn"); return false; }
void setBackdropMaterial(BackdropMaterial) { unsupported("win::setBackdropMaterial"); }
}

void Placement::setRoomNeeded(int value)
{
    if (m_roomNeeded == value)
        return;
    m_roomNeeded = value;
    emit roomNeededChanged();
}

void Placement::setRoomWanted(int value)
{
    if (m_roomWanted == value)
        return;
    m_roomWanted = value;
    emit roomWantedChanged();
}

void Placement::setRoomStep(int value)
{
    if (m_roomStep == value)
        return;
    m_roomStep = value;
    emit roomStepChanged();
}

void Placement::setContentSize(QSize value)
{
    if (m_contentSize == value)
        return;
    m_contentSize = value;
    emit contentSizeChanged();
    if (m_group == u"Clipboard" && m_window && m_window->isVisible())
        QTimer::singleShot(0,this,[this]{ if (m_window && m_window->isVisible()) placeOn(m_window->screen()); });
}

void Placement::setAnchorWidth(int value)
{
    if (m_anchorWidth == value)
        return;
    m_anchorWidth = value;
    emit anchorWidthChanged();
}

void FileDropTarget::setWindow(QWindow* value)
{
    if (m_window == value)
        return;
    m_window = value;
    emit windowChanged();
}

void FileDropTarget::setAcceptsLinks(bool value)
{
    if (value) unsupported("FileDropTarget::setAcceptsLinks");
}

void OpeningKeys::setWindow(QWindow* value)
{
    if (m_window == value)
        return;
    auto* observer = children().first();
    if (m_window) m_window->removeEventFilter(observer);
    m_window = value;
    if (m_window) m_window->installEventFilter(observer);
    emit windowChanged();
}

void OpeningKeys::setActive(bool value)
{
    if (m_active != value) { m_active = value; emit activeChanged(); }
}

void OpeningKeys::setTrigger(int value)
{
    if (m_trigger == value)
        return;
    m_trigger = value;
    emit triggerChanged();
}

void PopupReveal::setWindow(QQuickWindow* value)
{
    if (m_window == value)
        return;
    m_window = value;
    emit windowChanged();
}

} // namespace ws

#include <QDBusReply>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QCursor>
#include <QSettings>
namespace ws {
using namespace Qt::StringLiterals;
QScreen* activeOutput() { return kwinActiveOutput(); }

namespace layerfocus {
static desktop::FocusHooks& hooks()
{
    static desktop::FocusHooks value {
        {},
        [] { integration::returnFocus(); },
        [](QObject* context, std::function<void()> switched) {
            integration::observe(context,[switched=std::move(switched),epoch=paste::focusEpoch()]{
                if (paste::focusEpoch()!=epoch) switched();
            });
        },
        {},
        [] { return isolatedTest(); }
    };
    return value;
}
static desktop::Overlays& ready()
{
    static const bool installed=[]{ overlays().setFocusHooks(hooks()); return true; }();
    Q_UNUSED(installed)
    return overlays();
}
void acquire(QQuickWindow* window, std::function<void()> presented)
{
    if (!window) return;
    std::function<void(bool)> done;
    if (presented) done=[presented=std::move(presented)](bool shown){ if (shown) presented(); };
    ready().takeFocus(window,{},std::move(done));
}
void hidden(QQuickWindow* window) { overlays().focusHidden(window); }
void activated(QQuickWindow* window) { overlays().focusActivated(window); }
Ticket losing(QQuickWindow* window) { return overlays().focusLosing(window); }
void yield(QQuickWindow* window) { overlays().yieldFocus(window); }
}

void App::watchFirstFrame()
{
    const auto action = std::exchange(m_desktop->lastAction, 0);
    layerfocus::acquire(m_window, [this, action] {
        m_launcherRevealedAt = steadyMs();
        if (action) m_desktop->note("launcher-ms",int(*m_launcherRevealedAt-action));
        if (action && isolatedTest()) m_desktop->latency.append(*m_launcherRevealedAt - action);
        if (m_window->property("seasonalPending").toBool())
            m_launcher->setSeasonalPromptPending(true);
    });
}

void App::monitorOutputs()
{
    auto& hooks = layerfocus::hooks();
    // 诊断包只收事件名和数字。
    hooks.note = [desktop = m_desktop.get()](const char* name, int value) { desktop->note(name, value); };
    hooks.dismiss = [this](QQuickWindow* window) {
        // 固定住的窗口本来就该留着。
        if (window == m_window) {
            if (m_launcher->pinned()) return;
            qInfo("Hiding launcher: another window activated while it had no keyboard");
            hideLauncher();
        } else if (window == m_clipWindow) {
            if (m_clipboard->pinned()) return;
            qInfo("Hiding clipboard: another window activated while it had no keyboard");
            m_clipWindow->hide();
        } else window->hide();
    };
    layerfocus::ready().setFocusHooks(hooks);
    overlays().watchKeyboard(this);
    overlays().watchBubbles(this);
    auto reflow = [this](QScreen* screen) {
        if (!m_window || !screen || m_desktop->stopping) return;
        if (m_launcher->panel()) m_placement->placePanelOn(screen);
        else m_placement->placeOn(screen);
    };
    auto track = [this, reflow](QScreen* screen) {
        auto changed = [this, screen, reflow] {
            if (m_window && m_window->screen() == screen) reflow(screen);
        };
        if (auto* probe = overlays().watchWorkArea(screen)) {
            connect(probe, &QWindow::widthChanged, this, changed);
            connect(probe, &QWindow::heightChanged, this, changed);
        }
        connect(screen, &QScreen::geometryChanged, this, changed);
        connect(screen, &QScreen::availableGeometryChanged, this, changed);
        connect(screen, &QScreen::logicalDotsPerInchChanged, this, changed);
    };
    for (auto* screen : QGuiApplication::screens()) track(screen);
    overlays().settle();
    connect(qApp, &QGuiApplication::screenAdded, this, track);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this, reflow](QScreen* lost) {
        if (!m_window || m_desktop->stopping) return;
        if (isolatedTest()) qInfo() << "Output removed" << lost->name() << m_window->property("outputName");
        if (m_window->property("outputName").toString() != lost->name() && qApp->screens().size() > 1) return;
        const bool visible = m_window->isVisible();
        if (visible) qInfo("Remapping launcher: output removed");
        m_window->hide();
        m_window->destroy();
        QTimer::singleShot(0, this, [this, visible, reflow] {
            if (!m_window || m_desktop->stopping) return;
            reflow(activeOutput());
            if (visible) { watchFirstFrame(); m_window->show(); wake(); }
        });
    });
    connect(m_window, &QWindow::screenChanged, this, [this, reflow](QScreen* screen) {
        if (screen && qApp->screens().contains(screen) && m_window && m_window->property("outputName").toString() == screen->name()) reflow(screen);
    }, Qt::QueuedConnection);
}

void applyLayer(QQuickWindow* window, bool pinned)
{
    // 不能自己定位的桌面上就是普通窗口。
    if (QGuiApplication::platformName() != u"wayland" || !(overlays().features() & desktop::Overlays::Position)) return;
    window->setProperty("layerWindow", true);
    if (!window->property("trackingSize").toBool()) {
        window->setProperty("trackingSize", true);
        const auto resize = [window] {
            if (window->property("panel").toBool()) return;
            auto role = overlays().role(window);
            role.size = QHighDpi::toNativePixels(window->size().expandedTo(QSize(1, 1)), window);
            overlays().apply(window, nullptr, role);
        };
        QObject::connect(window, &QWindow::widthChanged, window, resize);
        QObject::connect(window, &QWindow::heightChanged, window, resize);
        QObject::connect(window, &QWindow::visibleChanged, window, [window](bool on) {
            if (!on) layerfocus::hidden(window);
        });
        resize();
    }
    auto role = overlays().role(window);
    role.scope = u"linuxshun"_s;
    role.level = pinned ? Role::Overlay : Role::Top;
    role.anchors = Qt::TopEdge | Qt::LeftEdge;
    if (!window->property("outputName").isValid()) role.activeScreen = true;
    role.reserve = window->property("launcher").isValid() ? 0 : -1;
    role.keepWhenDismissed = true;
    if (!window->isVisible()) role.keys = Role::Exclusive;
    role.activate = true;
    overlays().apply(window, nullptr, role);
}

void Placement::rememberWidth(int defaultWidth, int minimumWidth)
{
    m_defaultWidth = defaultWidth;
    m_minWidth = minimumWidth;
    auto& store = ini::Store::of(m_stateFile);
    m_wantedWidth = qMax(minimumWidth, store.value(m_group + u"/Width"_s, defaultWidth).toInt());
    m_anchor = store.value(m_group + u"/Anchor"_s, QPointF(0.5, 0.2)).toPointF();
    m_draggedAnchor = m_anchor;
}

static void moveLayer(QWindow* window, QPoint to)
{
    auto role = overlays().role(window);
    if (role.offset == to) return;
    role.offset = to;
    overlays().apply(window, nullptr, role);
    overlays().commit(window);
}

static void selectOutput(QWindow* window, QScreen* screen, bool useWorkArea)
{
    if (!window->property("layerWindow").toBool()) return;
    window->setProperty("outputName", screen->name());
    auto role = overlays().role(window);
    role.reserve = useWorkArea ? 0 : -1;
    overlays().apply(window, screen, role);
    if (window->screen() != screen) window->setScreen(screen);
}

static void positionWindow(QWindow* window, QScreen* screen, const QRect& rect)
{
    if (!window->property("layerWindow").toBool()) {
        window->setGeometry(rect);
        return;
    }
    auto role = overlays().role(window);
    role.size = QHighDpi::toNativePixels(rect.size().expandedTo(QSize(1, 1)), window);
    overlays().apply(window, nullptr, role);
    moveLayer(window, QHighDpi::toNativeLocalPosition(rect.topLeft() - screen->geometry().topLeft(), window));
}

void Placement::placeOn(QScreen* screen)
{
    if (!m_window) return;
    if (!screen) screen = m_window->screen();
    if (!screen) return;
    if (m_window->property("dragPoint").isValid() && m_window->property("moved").toBool()) return;
    if (m_panel) return placePanelOn(screen);
    selectOutput(m_window,screen,inWorkArea(m_group, m_window));
    const auto area = areaFor(m_group, m_window, screen);
    if (m_wantedWidth > 0) {
        int width = qMin(m_wantedWidth, qMax(1, area.width() - 16));
        if (m_boxWidth != width) { m_boxWidth = width; emit boxWidthChanged(); }
    }
    const int width = m_group == u"Clipboard" && m_anchorWidth ? m_anchorWidth : m_window->width();
    const int x = qBound(0, qRound(m_anchor.x() * area.width()) - width/2, qMax(0, area.width()-m_window->width()));
    const int y = qBound(0, qRound(m_anchor.y() * area.height()), qMax(0, area.height()-qMax(m_roomNeeded, m_window->height())));
    if (m_room != area.height() - y) { m_room = area.height() - y; emit roomChanged(); }
    positionWindow(m_window,screen,QRect(area.topLeft()+QPoint(x,y),m_window->size()));
}

void App::wake()
{
    layerfocus::acquire(m_window);
    if (m_index) m_index->shares().lookedAt(); // WebDAV 不通知停机，打开搜索框时确认一次
}
void Placement::resized() { if (m_window) placeOn(m_window->screen()); }
void Placement::keepHere() { ini::Store::of(m_stateFile).setValue(m_group+u"/Anchor"_s, m_anchor); }
#include "panelRect.inc"
    return {QPoint(x, y), size};
}

#include "panelFill.inc"
#include "panelDrag.inc"

void Placement::enterPanel(QScreen* screen)
{
    if (!m_window || m_panel) return;
    m_panel = true;
    setPanelFilled(m_panelFillWanted || m_defaultPanelFilled, false);
    placePanelOn(screen);
}

void Placement::placePanelOn(QScreen* screen)
{
    if (!m_panel || !screen || !m_window || screen->availableGeometry().isEmpty()) return;
    if (m_window->property("dragPoint").isValid() && m_window->property("moved").toBool()) return;
    selectOutput(m_window,screen,true);
    const auto rect = m_panelFilled ? workarea::relative(screen) : panelRect(screen);
    m_place = rect.topLeft();
    if (m_window->size() != rect.size()) m_window->resize(rect.size());
    positionWindow(m_window,screen,rect);
}

void Placement::savePanel()
{
    if (!m_window || !m_panel || m_panelFilled || !m_window->screen()) return;
    const QRect frame(m_place, m_window->size());
    const QRect area = workarea::relative(m_window->screen());
    if (area.isEmpty() || frame.width()<640 || frame.height()<360) return;
#include "panelSave.inc"

void Placement::leavePanel()
{
    m_displaySettle.stop();
    m_panel = false;
    m_windowSizing = false;
    setPanelFilled(false,false);
}
void Placement::attach(const QRect& box, QScreen* screen)
{
    if (!m_window) return;
    if (!screen) screen = QGuiApplication::screenAt(box.topLeft());
    if (!screen) screen = activeOutput();
    if (!screen) return;
    const auto area = areaFor(m_group, m_window, screen);
    const int below = area.bottom() - box.bottom();
    const int above = box.top() - area.top();
    const bool up = below < qMax(m_roomNeeded, m_window->height()) && above > below;
    if (m_above != up) { m_above = up; emit aboveChanged(); }
    const int y = up ? above - m_window->height() : box.bottom()+1-area.top();
    m_anchor = {double(box.x()-area.x()+m_window->width()/2)/area.width(), double(y)/area.height()};
    placeOn(screen);
}
void Placement::attachNative(const QRect& box) { attach(box); }
void App::placeClipboardBy(const QQuickItem* box)
{
    // 只有浮层知道自己在屏幕上的位置。普通窗口里的输入框不知道，放在记住的位置。
    auto* owner = box->window();
    const bool layer = owner->property("layerWindow").toBool();
    m_clipWindow->setProperty("inWorkArea", layer && overlays().role(owner).reserve == 0);
    if (!layer) {
        m_clipPlacement->restoreDraggedPosition();
        return m_clipPlacement->placeOn(activeOutput());
    }
    const QPointF origin = owner->screen()->geometry().topLeft() + QHighDpi::fromNativeLocalPosition(overlays().offset(owner), owner);
    m_clipPlacement->attach(QRectF(origin + box->mapToScene({}), box->size()).toAlignedRect(), owner->screen());
}
void App::hideClipboard(bool)
{
    if (!m_clipWindow || m_clipboard->dragging()) return;
    if (m_clipWindow->isVisible()) qInfo("Hiding clipboard: requested");
    if (m_clipboard->pinned() && m_clipWindow->isVisible()) {
        overlays().dropFocus(m_clipWindow);
        paste::activate(m_clipboard->target());
    } else m_clipWindow->hide();
}
void App::activateClipboard()
{
    if (!m_clipWindow || !m_clipWindow->isVisible()) return;
    layerfocus::acquire(m_clipWindow);
}
void App::engageClipboard() { activateClipboard(); }
void App::clipboardPinnedChanged()
{
    if (m_clipWindow && m_clipWindow->isVisible()) applyLayer(m_clipWindow, true);
}


}
