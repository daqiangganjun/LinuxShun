#include "Desktop.h"
#include "LayerFocus.h"
#include "LayerDrag.h"
#include "../ActiveOutput.h"
#include "../WorkArea.h"
#include "../integration/Bridge.h"
#include "platform/Paster.h"
#include <qpa/qplatformwindow_p.h>
#include <qpa/qwindowsysteminterface.h>
#include <qpa/qplatformscreen.h>
#include <unistd.h>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>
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
static void moveLayer(QWindow* window, const QMargins& margins);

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
    if (m_window->property("layerWindow").toBool() || m_window->property("previewLayer").toBool()) layerdrag::prepare();
    const auto point = mouse->position();
    // 预览窗口也是 layer surface，系统移动对它无效，只改边距。
    const bool preview = m_window->property("previewLayer").toBool();
    if (preview && m_window->property("dragPoint").isValid()
        && (mouse->type() == QEvent::MouseMove || mouse->type() == QEvent::MouseButtonRelease)) {
        const auto press = m_window->property("dragPoint").toPointF();
        if (!layerdrag::following(m_window)) {
            const auto margins = LayerShellQt::Window::get(m_window)->margins();
            layerdrag::follow(m_window, QHighDpi::toNativeLocalPosition(press, m_window.data()),
                [window = m_window, origin = QPoint(margins.left(), margins.top())] {
                    const auto travel = layerdrag::travel();
                    if (!window || !travel) return;
                    const auto to = origin + travel->toPoint();
                    moveLayer(window, {to.x(), to.y(), 0, 0});
                });
        }
        if (mouse->type() == QEvent::MouseButtonRelease) {
            layerdrag::stop();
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

// 搜索窗口以工作区为原点。剪贴板窗口仍以整屏为原点，拖动和摆放必须用同一个区域，否则会逐次偏移。
static QRect areaFor(const QString& group, QScreen* screen)
{
    return group == u"Launcher" ? workarea::relative(screen) : screen->availableGeometry();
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
            layerdrag::stop();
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
        const auto area = areaFor(m_group, screen);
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
        const auto margins = LayerShellQt::Window::get(m_window)->margins();
        const auto current = QHighDpi::fromNativeLocalPosition(QPoint(margins.left(), margins.top()), m_window.data())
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
        const auto travel = layerdrag::travel();
        if (!travel) return std::nullopt;
        return QHighDpi::fromNativeLocalPosition(*travel, m_window.data());
    };

    if (mouse->type() == QEvent::MouseButtonRelease || !mouse->buttons().testFlag(Qt::LeftButton)) {
        const bool moved = m_window->property("moved").toBool();
        // 与最后一段位移同批到达的松开，会让那段位移来不及应用。
        if (moved || m_sizing || resizing)
            if (const auto delta = pointerDelta()) drag(*delta, point, true);
        const bool relative = pointerDelta().has_value();
        const auto cursor = layerdrag::pointer();
        layerdrag::stop();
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
            const auto from = areaFor(m_group, home), area = areaFor(m_group, target);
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
    if (!layerdrag::following(m_window)) {
        layerdrag::follow(m_window, QHighDpi::toNativeLocalPosition(press, m_window.data()),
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
        const auto margins = LayerShellQt::Window::get(m_window)->margins();
        const auto x = QHighDpi::fromNativeLocalPosition(QPoint(margins.left(),0),m_window.data()).x();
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
    anchor = {0.5, 0.5 - 0.5 * m_window->height() / areaFor(m_group, m_window->screen()).height()};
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
            using Layer = LayerShellQt::Window;
            auto* layer=Layer::get(m_window);
            auto* owner=Layer::get(parent);
            const auto origin=owner->margins();
            if (owner->layer()==Layer::LayerOverlay) {
                owner->setLayer(Layer::LayerTop);
                parent->requestUpdate();
                layer->setProperty("restoreOwner",true);
                if (!layer->property("tracksOwner").toBool()) {
                    layer->setProperty("tracksOwner",true);
                    connect(m_window,&QWindow::visibleChanged,owner,[owner,parent,layer](bool visible){
                        if (!visible && layer->property("restoreOwner").toBool()) {
                            layer->setProperty("restoreOwner",false);
                            owner->setLayer(Layer::LayerOverlay);
                            parent->requestUpdate();
                        }
                    });
                }
            }
            // 边距的原点由独占区决定，菜单须与所属窗口一致，否则左侧或顶部有面板时会错开。
            const bool inWork=owner->exclusionZone()==0;
            const auto area=QHighDpi::toNativePixels(inWork ? workarea::relative(parent->screen()).size() : parent->screen()->size(),parent);
            const auto size=QHighDpi::toNativePixels(m_window->size(),parent);
            const auto offset=QHighDpi::toNativeLocalPosition(m_window->position()-parent->position(),parent);
            layer->setScreen(parent->screen());
            layer->setLayer(Layer::LayerOverlay);
            layer->setAnchors(Layer::Anchors(Layer::AnchorTop)|Layer::AnchorLeft);
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
            layer->setActivateOnShow(false);
            layer->setExclusiveZone(owner->exclusionZone());
            layer->setDesiredSize(size);
            layer->setMargins(QMargins(qBound(0,origin.left()+offset.x(),qMax(0,area.width()-size.width())),
                qBound(0,origin.top()+offset.y(),qMax(0,area.height()-size.height())),0,0));
        }
    } else if (parent && parent->property("layerWindow").toBool() && m_window->objectName() == u"seasonalThemePrompt") {
        using Layer = LayerShellQt::Window;
        auto* layer = Layer::get(m_window);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setLayer(Layer::LayerOverlay);
        layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
        layer->setExclusiveZone(Layer::get(parent)->exclusionZone());
        const auto anchor = [popup=QPointer(m_window.data()),owner=QPointer(parent),layer] {
            if (!owner || !popup) return;
            const auto origin = Layer::get(owner)->margins();
            auto offset = QHighDpi::toNativeLocalPosition(QPoint((owner->width()-popup->width())/2, -popup->height()-10),owner.data());
            if (origin.top()+offset.y()<0) offset.setY(QHighDpi::toNativePixels(owner->height()+10,owner.data()));
            layer->setScreen(owner->screen());
            layer->setDesiredSize(QHighDpi::toNativePixels(popup->size(),owner.data()));
            layer->setMargins(QMargins(qMax(0,origin.left()+offset.x()),origin.top()+offset.y(),0,0));
        };
        if (!layer->property("tracksLauncher").toBool()) {
            layer->setProperty("tracksLauncher",true);
            connect(Layer::get(parent),&Layer::marginsChanged,layer,anchor);
            connect(parent,&QWindow::screenChanged,layer,anchor);
            connect(parent,&QWindow::widthChanged,layer,anchor);
            connect(parent,&QWindow::heightChanged,layer,anchor);
            connect(m_window,&QWindow::widthChanged,layer,anchor);
            connect(m_window,&QWindow::heightChanged,layer,anchor);
        }
        anchor();
        QTimer::singleShot(0,layer,anchor);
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
bool nativeWindowCorners() { return false; }
bool setRoundedCorners(bool on) { if (on) unsupported("win::setRoundedCorners"); return false; }
bool roundedCorners() { return false; }
bool nativeBorder(WindowShadow) { return false; }
bool backdropSupported() { return false; }
bool materialsEnabled() { return false; }
bool energySaverOn() { unsupported("win::energySaverOn"); return false; }
void setBackdropMaterial(BackdropMaterial) { unsupported("win::setBackdropMaterial"); }
void styleFramelessWindow(QWindow* window, bool) { window->setFlag(Qt::FramelessWindowHint); }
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
using Layer = LayerShellQt::Window;
static Ticket current(QQuickWindow* window) { return window->property("revealTicket").toULongLong(); }

static Ticket serial=0;
// 诊断包只收事件名和数字。
static Desktop* diary=nullptr;
static void note(const char* name,int value) { if (diary && !QCoreApplication::closingDown()) diary->note(name,value); }

// 以合成器为准的键盘归属。窗口刚隐藏又显示时，Qt 会把“没有焦点窗口”排在队里，
// 随后收到的进入通知因为和尚未更新的旧值相同而被略过，焦点就此丢失。
class KeyboardOwner final : public QObject {
    wl_keyboard* keyboard;
    wl_surface* surface=nullptr;
    void check()
    {
        if (!surface || QGuiApplication::focusWindow() || QGuiApplication::applicationState()==Qt::ApplicationSuspended) return;
        for (auto* window : QGuiApplication::topLevelWindows()) {
            auto* native=window->isVisible() ? window->nativeInterface<QNativeInterface::Private::QWaylandWindow>() : nullptr;
            if (!native || native->surface()!=surface) continue;
            note("keyboard-owner-corrected",window->property("layerWindow").toBool());
            return QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window,Qt::ActiveWindowFocusReason);
        }
    }
    void later() { QTimer::singleShot(0,this,[this]{check();}); }
public:
    KeyboardOwner(QObject* parent,wl_seat* seat) : QObject(parent), keyboard(wl_seat_get_keyboard(seat))
    {
        static constexpr wl_keyboard_listener listener {
            [](void*,wl_keyboard*,uint32_t,int fd,uint32_t){::close(fd);},
            [](void* data,wl_keyboard*,uint32_t,wl_surface* entered,wl_array*) {
                auto* self=static_cast<KeyboardOwner*>(data);
                self->surface=entered;
                self->later();
            },
            [](void* data,wl_keyboard*,uint32_t,wl_surface*){static_cast<KeyboardOwner*>(data)->surface=nullptr;},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,int32_t,int32_t){}
        };
        wl_keyboard_add_listener(keyboard,&listener,this);
        connect(qGuiApp,&QGuiApplication::focusWindowChanged,this,[this](QWindow* focus){ if (!focus) later(); });
    }
    ~KeyboardOwner() override
    {
        if (wl_keyboard_get_version(keyboard)>=WL_KEYBOARD_RELEASE_SINCE_VERSION) wl_keyboard_release(keyboard);
        else wl_keyboard_destroy(keyboard);
    }
};
static void followKeyboard(QObject* parent,Desktop* desktop)
{
    diary=desktop;
    QObject::connect(qGuiApp,&QCoreApplication::aboutToQuit,parent,[]{ diary=nullptr; });
    auto* wayland=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
    if (wayland && wayland->seat() && wayland->keyboard()) new KeyboardOwner(parent,wayland->seat());
}
static bool fault(QQuickWindow* window,const char* name)
{
    return window->property("focusFault").toByteArray()==name && isolatedTest();
}

// 没有键盘的窗口照常显示，点一下重新取焦。
// 没取到键盘的窗口在切换到别的程序后收起，走和平时一样的收起流程。
static std::function<void(QQuickWindow*)> dismissWaiting;
class Waiting final : public QObject {
    QQuickWindow* window;
    wl_callback* settled=nullptr;
    static inline QHash<QQuickWindow*,Waiting*> active;
    explicit Waiting(QQuickWindow* target) : QObject(target), window(target)
    {
        delete active.value(target);
        active.insert(target,this);
        window->installEventFilter(this);
        connect(window,&QWindow::visibleChanged,this,[this](bool on){ if (!on) deleteLater(); });
    }
public:
    ~Waiting() override
    {
        active.remove(window);
        if (settled) wl_callback_destroy(settled);
    }
    static void end(QQuickWindow* target) { delete active.value(target); }
    static bool contains(QQuickWindow* target) { return active.contains(target); }
    // 没取到焦点。绝不占着键盘，换到别的窗口就收起。合成器不肯给焦点时也只会停在这个状态。
    static void lost(QQuickWindow* window)
    {
        auto* self=new Waiting(window);
        // 映射要等首帧画完，KWin 可能在放弃之后才把键盘给过来，那时也要还回去。
        connect(window,&QWindow::activeChanged,self,[window]{ if (window->isActive()) integration::returnFocus(); },Qt::QueuedConnection);
        integration::returnFocus();
        auto* wayland=qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland) return;
        // 交还键盘会让原来的窗口重新激活，等这件事完成再开始留意窗口切换。
        self->settled=wl_display_sync(wayland->display());
        static constexpr wl_callback_listener listener{[](void* data,wl_callback*,uint32_t) {
            auto* self=static_cast<Waiting*>(data);
            wl_callback_destroy(std::exchange(self->settled,nullptr));
            integration::observe(self,[window=self->window,epoch=paste::focusEpoch()]{
                if (paste::focusEpoch()==epoch || !window->isVisible()) return;
                if (dismissWaiting) dismissWaiting(window);
                else window->hide();
            });
        }};
        wl_callback_add_listener(self->settled,&listener,self);
    }
    // 主动让给自己的另一个窗口。
    static void yielded(QQuickWindow* window) { new Waiting(window); }
    bool eventFilter(QObject*,QEvent* event) override
    {
        if (event->type()==QEvent::MouseButtonPress) QTimer::singleShot(0,window,[target=window]{acquire(target);});
        return false;
    }
};

static void release(QQuickWindow* window,bool failed)
{
    window->setProperty("revealTicket",++serial);
    window->setProperty("receivedFocus",false);
    window->setProperty("composited",false);
    auto* layer=Layer::get(window);
    layer->setKeyboardInteractivity(failed ? Layer::KeyboardInteractivityNone : Layer::KeyboardInteractivityOnDemand);
    auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (native && native->surface()) {
        wl_surface_commit(native->surface());
        wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
    }
    if (failed) {
        window->setProperty("focusFailed",true);
        qWarning("Keyboard handoff failed; released the layer keyboard");
        // 十进制各位依次为：已显露、首帧已提交、首帧已合成、Qt 认为是活动窗口。
        note("keyboard-handoff-failed",1000*window->isExposed()+100*window->property("presented").toBool()
            +10*window->property("firstFrameAck").isValid()+window->isActive());
        Waiting::lost(window);
    }
}
class Handoff final : public QObject {
    QQuickWindow* target;
    struct Key {
        QPointer<QObject> recipient;
        std::unique_ptr<QKeyEvent> event;
    };
    std::vector<Key> pending;
    wl_keyboard* keyboard = nullptr;
    wl_surface* entered = nullptr;
    // 只核对 KWin 给本客户端的焦点，不解析键盘映射或按键。
    void observeFocus()
    {
        auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland || !wayland->seat() || !wayland->keyboard()) return;
        static const wl_keyboard_listener listener {
            [](void*,wl_keyboard*,uint32_t,int fd,uint32_t){::close(fd);},
            [](void* data,wl_keyboard*,uint32_t,wl_surface* surface,wl_array*) {
                auto* self=static_cast<Handoff*>(data);
                self->entered=surface;
                QMetaObject::invokeMethod(self,[self]{
                    if (active==self) activated(self->target);
                },Qt::QueuedConnection);
            },
            [](void* data,wl_keyboard*,uint32_t,wl_surface*){static_cast<Handoff*>(data)->entered=nullptr;},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t){},
            [](void*,wl_keyboard*,int32_t,int32_t){}
        };
        keyboard=wl_seat_get_keyboard(wayland->seat());
        wl_keyboard_add_listener(keyboard,&listener,this);
    }
    bool eventFilter(QObject* receiver, QEvent* event) override
    {
        if (event->type()==QEvent::Show && receiver!=target) {
            auto* other=qobject_cast<QWindow*>(receiver);
            if (other && other->type()==Qt::Window && !other->property("layerWindow").toBool()) yield(target);
            return false;
        }
        if ((event->type()!=QEvent::KeyPress && event->type()!=QEvent::KeyRelease)
            || !target->isVisible() || receiver!=target) return false;
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key()==Qt::Key_Escape) return false;
        if (key->key()>=Qt::Key_Shift && key->key()<=Qt::Key_Alt) return false;
        if (pending.size()>=64) return false;
        pending.push_back({target->activeFocusItem() ? static_cast<QObject*>(target->activeFocusItem()) : receiver, std::unique_ptr<QKeyEvent>(key->clone())});
        return true;
    }
    static inline Handoff* active = nullptr;
public:
    explicit Handoff(QQuickWindow* window) : QObject(window), target(window)
    {
        if (active) active->stop(false);
        window->setProperty("revealTicket",++serial);
        window->setProperty("focusFailed",false);
        Waiting::end(window);
        active = this;
        observeFocus();
        qApp->installEventFilter(this);
        connect(window,&QWindow::visibleChanged,this,[this](bool visible){
            if (!visible) stop(false);
        });
        connect(window,&QQuickWindow::activeFocusItemChanged,this,[window]{
            if (window->property("receivedFocus").toBool()) deliver(window);
        });
        connect(window,&QWindow::activeChanged,this,[window]{activated(window);},Qt::QueuedConnection);
        QTimer::singleShot(1500,this,[this]{
            if (active!=this) return;
            stop(false,true);
        });
    }
    ~Handoff() override
    {
        if (active==this) active=nullptr;
        if (!keyboard) return;
        if (wl_keyboard_get_version(keyboard)>=WL_KEYBOARD_RELEASE_SINCE_VERSION) wl_keyboard_release(keyboard);
        else wl_keyboard_destroy(keyboard);
    }
    static void relinquish(QQuickWindow* window)
    {
        if (active && active->target==window) active->stop(false);
        hidden(window);
        Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        if (auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>(); native && native->surface()) {
            wl_surface_commit(native->surface());
            wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
        }
    }
    static bool pendingFor(QQuickWindow* window) { return active && active->target==window; }
    static void give(QQuickWindow* window) { if (pendingFor(window)) active->stop(false); }
    static void fail(QQuickWindow* window, Ticket ticket)
    {
        if (active && active->target==window && current(window)==ticket) active->stop(false,true);
    }
    static bool reconcile(QQuickWindow* window)
    {
        if (window->property("focusFailed").toBool() || fault(window,"retry") || fault(window,"timeout")) return false;
        if (!active || active->target!=window || !active->keyboard) return true;
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (!native || !active->entered || native->surface()!=active->entered) return false;
        // 同一 wl_surface 快速重映射时，Qt 可能把成对的 leave/enter 合并掉。
        if (qApp->focusWindow()!=window)
            QWindowSystemInterface::handleFocusWindowChanged<QWindowSystemInterface::SynchronousDelivery>(window,Qt::ActiveWindowFocusReason);
        return true;
    }
    static void deliver(QQuickWindow* window)
    {
        auto* owner = active;
        if (!owner || owner->target!=window) return;
        QMetaObject::invokeMethod(owner,[owner,window] {
            if (window->isActive() && qApp->focusWindow()==window && window->activeFocusItem()) owner->stop(true);
        }, Qt::QueuedConnection);
    }
    void stop(bool accept,bool failed=false)
    {
        if (active!=this) return;
        active=nullptr;
        qApp->removeEventFilter(this);
        deleteLater();
        if (!accept) release(target,failed);
        for (auto& key : pending) {
            if (!key.recipient) continue;
            auto* receiver = accept && target->isVisible() && qApp->focusWindow()==target
                && (key.recipient==target || key.recipient==target->activeFocusItem()) ? target : key.recipient.data();
            QCoreApplication::sendEvent(receiver,key.event.get());
        }
    }
};

void hidden(QQuickWindow* window)
{
    window->setProperty("revealTicket", ++serial);
    window->setProperty("firstFrameAck",{});
    window->setProperty("presented",false);
    window->setProperty("composited",false);
    window->setProperty("receivedFocus",false);
}

void activated(QQuickWindow* window)
{
    if (!window || !window->isVisible() || !window->isExposed() || !window->property("presented").toBool()
        || !window->property("composited").toBool()) return;
    // 让出或放弃之后，迟到的激活不能恢复键盘交互：KWin 会当即把焦点从别的窗口激活回来。
    if (Waiting::contains(window)) return;
    if (!Handoff::reconcile(window) || !window->isActive() || qApp->focusWindow()!=window) return;
    Handoff::deliver(window);
    window->setProperty("receivedFocus",true);
    Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
    if (auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>(); native && native->surface())
        wl_surface_commit(native->surface());
}

// Qt 的 frameSwapped 只代表已提交，复用同一窗口时 active 还可能来自旧表面。
class FrameAck final : public QObject {
    QQuickWindow* window;
    Ticket ticket;
    wl_callback* callback=nullptr;
    int phase=0;

    bool valid() const
    {
        return ticket==current(window) && window->isVisible() && !window->property("receivedFocus").toBool();
    }
    void observe(wl_callback* next)
    {
        if (callback) wl_callback_destroy(callback);
        callback=next;
        static const wl_callback_listener listener{[](void* ptr,wl_callback*,uint32_t) {
            auto* self=static_cast<FrameAck*>(ptr);
            wl_callback_destroy(std::exchange(self->callback,nullptr));
            QMetaObject::invokeMethod(self,[self]{self->complete();},Qt::QueuedConnection);
        }};
        wl_callback_add_listener(callback,&listener,this);
    }
    void complete()
    {
        if (!valid()) return deleteLater();
        // Qt Wayland 在 enter/leave 后异步同步焦点，先让这些事件到达，再核对本次激活。
        if (phase==0) window->setProperty("firstFrameAck",QVariant::fromValue(ticket));
        if (phase++) {
            window->setProperty("composited",true);
            activated(window);
            if (!valid()) return deleteLater();
            if (phase>6) { Handoff::fail(window,ticket); return deleteLater(); }
            auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
            if (!native || !native->surface()) { Handoff::fail(window,ticket); return deleteLater(); }
            auto* layer=Layer::get(window);
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
            wl_surface_commit(native->surface());
            layer->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
            wl_surface_commit(native->surface());
            window->requestActivate();
            window->update();
        }
        observe(wl_display_sync(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display()));
    }
public:
    explicit FrameAck(QQuickWindow* target) : QObject(target), window(target), ticket(current(target))
    {
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (!native || !native->surface() || fault(window,"surface")) { Handoff::fail(window,ticket); deleteLater(); return; }
        observe(wl_surface_frame(native->surface()));
        connect(window,&QWindow::visibleChanged,this,[this](bool on){ if (!on) deleteLater(); });
        window->update();
        QTimer::singleShot(160,this,[this] {
            if (phase==0 && callback && valid()) complete();
        });
    }
    ~FrameAck() override { if (callback) wl_callback_destroy(callback); }
};

void yield(QQuickWindow* window)
{
    if (!window || !Handoff::pendingFor(window)) return;
    Handoff::give(window);
    // 当作已经取过焦点，这样另一个窗口拿到焦点后，未固定的窗口照常收起。
    for (const char* step : {"presented","composited","receivedFocus"}) window->setProperty(step,true);
    // 可点选的窗口在映射时也会被激活，所以完全不接收键盘，点到它时再重新取焦。
    auto* layer=Layer::get(window);
    layer->setActivateOnShow(false);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (native && native->surface()) wl_surface_commit(native->surface());
    Waiting::yielded(window);
}

Ticket losing(QQuickWindow* window)
{
    return window && window->isVisible() && !window->isActive() && window->property("receivedFocus").toBool()
        ? current(window) : 0;
}

void acquire(QQuickWindow* window, std::function<void()> presented)
{
    if (!window || !window->property("layerWindow").toBool()) return;
    if (!presented && window->property("receivedFocus").toBool() && window->isActive()) return;
    if (presented || !Handoff::pendingFor(window)) {
        hidden(window);
        new Handoff(window);
        const auto ticket = current(window);
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [window,ticket,presented] {
            if (current(window)!=ticket) {
                // 中途让出了焦点，窗口仍然显示了。
                if (presented && window->isVisible() && window->property("receivedFocus").toBool()) presented();
                return;
            }
            if (!window->isVisible()) return;
            if (!window->isExposed() || fault(window,"frame")) { Handoff::fail(window,ticket); return; }
            if (fault(window,"timeout")) return;
            window->setProperty("presented",true);
            new FrameAck(window);
            if (current(window)!=ticket) return;
            if (presented) presented();
            activated(window);
            if (!window->isActive()) window->requestActivate();
        }, Qt::ConnectionType(Qt::SingleShotConnection | Qt::QueuedConnection));
    }
    Layer::get(window)->setActivateOnShow(true);
    Layer::get(window)->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
    if (window->isVisible()) {
        window->requestActivate();
        window->update();
    }
}
}

// 提示、名称气泡、历史下拉等“不接受焦点”的子窗口。作为普通顶层窗口时，KWin 会把它放到屏幕中央
// 并交给它键盘：按键丢失，它一关闭搜索框就失去焦点而收起。改成不取键盘的 layer surface。
class BubbleLayers final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() != QEvent::Show) return false;
        auto* bubble = qobject_cast<QWindow*>(object);
        // 菜单由 PopupReveal 处理，预览和季节提示各有自己的摆放。
        if (!bubble || !bubble->flags().testFlag(Qt::WindowDoesNotAcceptFocus)
            || bubble->property("layerWindow").toBool() || bubble->property("previewLayer").toBool()
            || bubble->property("entries").isValid() || bubble->objectName() == u"seasonalThemePrompt") return false;
        auto* owner = bubble->property("bubbleOwner").value<QWindow*>();
        const bool first = !owner;
        if (first) {
            owner = bubble->property("layerOwner").value<QWindow*>();
            if (!owner) owner = bubble->transientParent();
        }
        if (!owner || !owner->property("layerWindow").toBool()) return false;
        using Layer = LayerShellQt::Window;
        bubble->setProperty("bubbleOwner", QVariant::fromValue(owner));
        bubble->setTransientParent(nullptr);
        auto* layer = Layer::get(bubble);
        layer->setScope(u"linuxshun-bubble"_s);
        layer->setLayer(Layer::LayerOverlay);
        layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setExclusiveZone(Layer::get(owner)->exclusionZone());
        layer->setScreen(owner->screen());
        const auto place = [bubble = QPointer(bubble), owner = QPointer(owner)] {
            if (!bubble || !owner) return;
            const auto origin = Layer::get(owner)->margins();
            const auto offset = QHighDpi::toNativeLocalPosition(bubble->position() - owner->position(), owner.data());
            auto* layer = Layer::get(bubble);
            const auto size = QHighDpi::toNativePixels(bubble->size().expandedTo(QSize(1, 1)), owner.data());
            if (layer->desiredSize() != size) layer->setDesiredSize(size);
            moveLayer(bubble, {origin.left() + offset.x(), origin.top() + offset.y(), 0, 0});
        };
        if (first) {
            connect(bubble, &QWindow::xChanged, bubble, place);
            connect(bubble, &QWindow::yChanged, bubble, place);
            connect(bubble, &QWindow::widthChanged, bubble, place);
            connect(bubble, &QWindow::heightChanged, bubble, place);
            connect(Layer::get(owner), &Layer::marginsChanged, bubble, place);
        }
        place();
        return false;
    }
};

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
    layerfocus::followKeyboard(this,m_desktop.get());
    if (QGuiApplication::platformName() == u"wayland") qApp->installEventFilter(new BubbleLayers(this));
    layerfocus::dismissWaiting = [this](QQuickWindow* window) {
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
    auto reflow = [this](QScreen* screen) {
        if (!m_window || !screen || m_desktop->stopping) return;
        if (m_launcher->panel()) m_placement->placePanelOn(screen);
        else m_placement->placeOn(screen);
    };
    auto track = [this, reflow](QScreen* screen) {
        auto changed = [this, screen, reflow] {
            if (m_window && m_window->screen() == screen) reflow(screen);
        };
        if (auto* probe = workarea::observe(screen)) {
            connect(probe, &QWindow::widthChanged, this, changed);
            connect(probe, &QWindow::heightChanged, this, changed);
        }
        connect(screen, &QScreen::geometryChanged, this, changed);
        connect(screen, &QScreen::availableGeometryChanged, this, changed);
        connect(screen, &QScreen::logicalDotsPerInchChanged, this, changed);
    };
    for (auto* screen : QGuiApplication::screens()) track(screen);
    workarea::settle();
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
    if (QGuiApplication::platformName() != u"wayland") return;
    using Layer = LayerShellQt::Window;
    window->setProperty("layerWindow", true);
    auto* layer = Layer::get(window);
    if (!layer->property("trackingSize").toBool()) {
        layer->setProperty("trackingSize", true);
        const auto resize = [window, layer] {
            if (window->property("panel").toBool()) return;
            const auto size = QHighDpi::toNativePixels(window->size().expandedTo(QSize(1, 1)), window);
            if (layer->desiredSize() != size) layer->setDesiredSize(size);
        };
        QObject::connect(window, &QWindow::widthChanged, layer, resize);
        QObject::connect(window, &QWindow::heightChanged, layer, resize);
        QObject::connect(window, &QWindow::visibleChanged, layer, [window](bool on) {
            if (!on) layerfocus::hidden(window);
        });
        resize();
    }
    layer->setScope(u"linuxshun"_s);
    layer->setLayer(pinned ? Layer::LayerOverlay : Layer::LayerTop);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    if (!window->property("outputName").isValid()) layer->setWantsToBeOnActiveScreen(true);
    layer->setExclusiveZone(window->property("launcher").isValid() ? 0 : -1);
    layer->setCloseOnDismissed(false);
    if (!window->isVisible()) layer->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
    layer->setActivateOnShow(true);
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

// 边距要随 surface 提交才生效；画面没有变化时 Qt 不会提交，窗口会停着不动，之后一次跳过去。
static void moveLayer(QWindow* window, const QMargins& margins)
{
    auto* layer = LayerShellQt::Window::get(window);
    if (layer->margins() == margins) return;
    layer->setMargins(margins);
    auto* native = window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (!window->isVisible() || !native || !native->surface()) return;
    wl_surface_commit(native->surface());
    wl_display_flush(qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>()->display());
}

static void selectOutput(QWindow* window, QScreen* screen, bool useWorkArea)
{
    if (!window->property("layerWindow").toBool()) return;
    window->setProperty("outputName", screen->name());
    auto* layer = LayerShellQt::Window::get(window);
    layer->setScreen(screen);
    layer->setExclusiveZone(useWorkArea ? 0 : -1);
    if (window->screen() != screen) window->setScreen(screen);
}

static void positionWindow(QWindow* window, QScreen* screen, const QRect& rect)
{
    if (!window->property("layerWindow").toBool()) {
        window->setGeometry(rect);
        return;
    }
    auto* layer = LayerShellQt::Window::get(window);
    const auto size = QHighDpi::toNativePixels(rect.size().expandedTo(QSize(1, 1)), window);
    const auto offset = QHighDpi::toNativeLocalPosition(rect.topLeft() - screen->geometry().topLeft(), window);
    if (layer->desiredSize() != size) layer->setDesiredSize(size);
    moveLayer(window, {offset.x(), offset.y(), 0, 0});
}

void Placement::placeOn(QScreen* screen)
{
    if (!m_window) return;
    if (!screen) screen = m_window->screen();
    if (!screen) return;
    if (m_window->property("dragPoint").isValid() && m_window->property("moved").toBool()) return;
    if (m_panel) return placePanelOn(screen);
    selectOutput(m_window,screen,m_group == u"Launcher");
    const auto area = areaFor(m_group, screen);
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
    const auto area = screen->availableGeometry();
    const int below = area.bottom() - box.bottom();
    const int above = box.top() - area.top();
    const bool up = below < qMax(m_roomNeeded, m_window->height()) && above > below;
    if (m_above != up) { m_above = up; emit aboveChanged(); }
    const int y = up ? above - m_window->height() : box.bottom()+1-area.top();
    m_anchor = {double(box.x()-area.x()+m_window->width()/2)/area.width(), double(y)/area.height()};
    placeOn(screen);
}
void Placement::attachNative(const QRect& box) { attach(box); }
void App::hideClipboard(bool)
{
    if (!m_clipWindow || m_clipboard->dragging()) return;
    if (m_clipWindow->isVisible()) qInfo("Hiding clipboard: requested");
    if (m_clipboard->pinned() && m_clipWindow->isVisible()) {
        layerfocus::Handoff::relinquish(m_clipWindow);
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
