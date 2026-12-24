#include "Desktop.h"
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
    if (!mouse || !m_window || watched != m_window) return false;
    const auto point = mouse->position();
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
            if (!m_window->property("moved").toBool()) emit handleClicked(mouse->button());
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
        if (edges && m_window->startSystemResize(edges)) return true;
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
    if (!m_window->property("layerWindow").toBool()) return m_window->startSystemMove();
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
    return screen->availableGeometry();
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

Placement::Placement(QString state, QString group, QObject* parent)
    : QObject(parent), m_stateFile(std::move(state)), m_group(std::move(group)), m_anchor(0.5, 0.2)
{
    m_room = QGuiApplication::primaryScreen()->availableGeometry().height();
}
Placement::~Placement() = default;
void Placement::setWindow(QWindow* window)
{
    if (m_window) m_window->removeEventFilter(this);
    m_window = window;
    if (window) window->installEventFilter(this);
}
bool Placement::eventFilter(QObject* watched, QEvent* event)
{
    using namespace Qt::StringLiterals;
    auto* mouse = dynamic_cast<QMouseEvent*>(event);
    if (watched == m_window && event->type() == QEvent::DevicePixelRatioChange && m_window)
        QTimer::singleShot(0, this, [this] { if (m_window) placeOn(m_window->screen()); });
    if (watched != m_window || !mouse || !m_window->property("layerWindow").toBool()) return false;
    const auto point = mouse->position();
    const bool panel = m_window->property("panel").toBool();
    if (mouse->button() == Qt::LeftButton && m_defaultWidth && !panel && (point.x() < 5 || point.x() >= m_window->width()-5)) {
        if (mouse->type() == QEvent::MouseButtonDblClick) { resetWidth(); return true; }
        if (mouse->type() == QEvent::MouseButtonPress) {
            m_sizing = true;
            emit sizingChanged();
            return true;
        }
    }
    const auto start = m_window->property("dragPoint");
    if (!start.isValid() && !m_sizing) return false;
    if (mouse->type() == QEvent::MouseButtonRelease || !mouse->buttons().testFlag(Qt::LeftButton)) {
        m_window->setProperty("dragPoint", {});
        auto& state = ini::Store::of(m_stateFile);
        if (m_sizing) {
            m_sizing = false;
            state.setValue(m_group + u"/Width"_s, m_wantedWidth);
            emit sizingChanged();
            return true;
        }
        if (m_window->property("moved").toBool()) {
            if (panel) state.setValue(m_group + u"/PanelAnchor"_s, m_panelAnchor);
            else {
                m_draggedAnchor = m_anchor;
                state.setValue(m_group + u"/Anchor"_s, m_anchor);
            }
            emit userMoved();
        }
        return false;
    }
    if (mouse->type() != QEvent::MouseMove) return false;
    const auto area = m_window->screen()->availableGeometry();
    if (m_sizing) {
        m_wantedWidth = qBound(m_minWidth, qRound(qAbs(point.x() * 2 - m_window->width())), qMax(m_minWidth, area.width()-16));
    } else {
        const auto delta = point - start.toPointF();
        if (!m_window->property("moved").toBool() && delta.manhattanLength() < qApp->styleHints()->startDragDistance()) return true;
        m_window->setProperty("moved", true);
        auto* layer = LayerShellQt::Window::get(m_window);
        const auto pos = QHighDpi::fromNativeLocalPosition(QPoint(layer->margins().left(), layer->margins().top()), m_window.data());
        auto& anchor = panel ? m_panelAnchor : m_anchor;
        anchor.setX(qBound(0., (pos.x() + m_window->width()/2. + delta.x()) / area.width(), 1.));
        anchor.setY(qBound(0., (pos.y() + delta.y()) / area.height(), 1.));
        if (qAbs(anchor.x() - 0.5) * area.width() <= 12) anchor.setX(0.5);
    }
    placeOn(m_window->screen());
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
    return m_window ? m_window->screen()->availableGeometry().right() - m_window->geometry().right() : 0;
}
void Placement::centerOnScreen()
{
    if (!m_window) return;
    if (!m_window->property("layerWindow").toBool()) {
        m_window->setPosition(m_window->screen()->availableGeometry().center() - QRect({}, m_window->size()).center());
        return;
    }
    m_anchor = {0.5, 0.5 - 0.5 * m_window->height() / m_window->screen()->availableGeometry().height()};
    placeOn(m_window->screen());
}
void Placement::moveHome()
{
    m_anchor = {0.5, 0.2};
    if (m_window) placeOn(m_window->screen());
}
void Placement::togglePanelFill()
{
    if (!m_window)
        return;
    m_panelFilled = !m_panelFilled;
    if (m_panelFilled) {
        m_panelUnfilled = m_window->geometry();
        m_window->setGeometry(m_window->screen()->availableGeometry());
    } else if (m_panelUnfilled) {
        m_window->setGeometry(*m_panelUnfilled);
    }
    emit panelFilledChanged();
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
    m_anchor = m_draggedAnchor;
    if (m_window) placeOn(m_window->screen());
}

PopupReveal::PopupReveal(QObject* parent) : QObject(parent) {}
PopupReveal::~PopupReveal() = default;
void PopupReveal::show()
{
    if (!m_window) return;
    auto* parent = m_window->transientParent();
    if (parent && parent->property("layerWindow").toBool() && m_window->objectName() == u"seasonalThemePrompt") {
        using Layer = LayerShellQt::Window;
        auto* layer = Layer::get(m_window);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
        layer->setActivateOnShow(false);
        layer->setLayer(Layer::LayerOverlay);
        layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
        layer->setExclusiveZone(-1);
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
void setCloaked(QWindow*, bool) { unsupported("win::setCloaked"); }
bool nativeWindowCorners() { return false; }
bool setRoundedCorners(bool on) { if (on) unsupported("win::setRoundedCorners"); return false; }
bool roundedCorners() { return false; }
bool nativeBorder(WindowShadow) { return false; }
bool backdropSupported() { return false; }
bool materialsEnabled() { return false; }
bool energySaverOn() { unsupported("win::energySaverOn"); return false; }
void setBackdropMaterial(BackdropMaterial) { unsupported("win::setBackdropMaterial"); }
void setDarkFrame(QWindow*, bool) { unsupported("win::setDarkFrame"); }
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
QScreen* activeOutput()
{
    const auto screens = QGuiApplication::screens();
    if (screens.size() > 1) {
        const auto request = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/KWin"_s, u"org.kde.KWin"_s, u"activeOutputName"_s);
        QDBusReply<QString> output = QDBusConnection::sessionBus().call(request, QDBus::Block, 80);
        for (auto* screen : screens) if (screen->name() == output.value()) return screen;
        qWarning("Cannot resolve KWin active output");
    }
    return QGuiApplication::primaryScreen();
}

void App::watchFirstFrame()
{
    m_window->setProperty("receivedFocus", false);
    if (m_window->property("layerWindow").toBool())
        LayerShellQt::Window::get(m_window)->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    const auto serial = ++m_desktop->revealSerial;
    const auto action = std::exchange(m_desktop->lastAction, 0);
    connect(m_window, &QQuickWindow::frameSwapped, this, [this, serial, action] {
        if (serial != m_desktop->revealSerial || !m_window || !m_window->isVisible() || !m_window->isExposed()) return;
        m_launcherRevealedAt = steadyMs();
        if (m_window->isActive() && qApp->focusWindow() == m_window) {
            m_window->setProperty("receivedFocus", true);
            LayerShellQt::Window::get(m_window)->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
        } else if (!m_window->property("receivedFocus").toBool()) {
            wake();
        }
        if (action && isolatedTest()) m_desktop->latency.append(*m_launcherRevealedAt - action);
        if (m_window->property("seasonalPending").toBool())
            m_launcher->setSeasonalPromptPending(true);
    }, Qt::ConnectionType(Qt::SingleShotConnection | Qt::QueuedConnection));
}

void App::monitorOutputs()
{
    auto reflow = [this](QScreen* screen) {
        if (!m_window || !screen || m_desktop->stopping) return;
        if (m_launcher->panel()) m_placement->placePanelOn(screen);
        else m_placement->placeOn(screen);
    };
    auto track = [this, reflow](QScreen* screen) {
        auto changed = [this, screen, reflow] {
            if (m_window && m_window->screen() == screen) reflow(screen);
        };
        connect(screen, &QScreen::geometryChanged, this, changed);
        connect(screen, &QScreen::availableGeometryChanged, this, changed);
        connect(screen, &QScreen::logicalDotsPerInchChanged, this, changed);
    };
    for (auto* screen : QGuiApplication::screens()) track(screen);
    connect(qApp, &QGuiApplication::screenAdded, this, track);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this, reflow](QScreen* lost) {
        if (!m_window || m_desktop->stopping) return;
        if (isolatedTest()) qInfo() << "Output removed" << lost->name() << m_window->property("outputName");
        if (m_window->property("outputName").toString() != lost->name() && qApp->screens().size() > 1) return;
        const bool visible = m_window->isVisible();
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
            const auto size = QHighDpi::toNativePixels(window->size().expandedTo(QSize(1, 1)), window);
            if (layer->desiredSize() != size) layer->setDesiredSize(size);
        };
        QObject::connect(window, &QWindow::widthChanged, layer, resize);
        QObject::connect(window, &QWindow::heightChanged, layer, resize);
        QObject::connect(window, &QWindow::activeChanged, layer, [window, layer] {
            if (window->isVisible() && window->isActive() && !window->property("receivedFocus").isValid())
                layer->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
        });
        QObject::connect(window, &QWindow::visibleChanged, layer, [layer](bool on) {
            if (!on) layer->setKeyboardInteractivity(Layer::KeyboardInteractivityExclusive);
        });
        resize();
    }
    layer->setScope(u"linuxshun"_s);
    layer->setLayer(pinned ? Layer::LayerOverlay : Layer::LayerTop);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    if (!window->property("outputName").isValid()) layer->setWantsToBeOnActiveScreen(true);
    layer->setExclusiveZone(-1);
    layer->setCloseOnDismissed(false);
    layer->setKeyboardInteractivity(window->isVisible() ? Layer::KeyboardInteractivityOnDemand : Layer::KeyboardInteractivityExclusive);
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
    m_panelAnchor = store.value(m_group + u"/PanelAnchor"_s, m_panelAnchor).toPointF();
}

void Placement::placeOn(QScreen* screen)
{
    if (!m_window) return;
    if (!screen) screen = m_window->screen();
    auto* window = qobject_cast<QQuickWindow*>(m_window.data());
    if (!screen) return;
    if (window && window->property("layerWindow").toBool()) {
        auto* layer = LayerShellQt::Window::get(window);
        window->setProperty("outputName", screen->name());
        layer->setScreen(screen);
        if (window->screen() != screen) window->setScreen(screen);
        layer->setDesiredSize(QHighDpi::toNativePixels(window->size().expandedTo(QSize(1, 1)), window));
    }
    const auto area = screen->availableGeometry();
    if (m_wantedWidth > 0) {
        int width = qMin(m_wantedWidth, qMax(1, area.width() - 16));
        if (m_boxWidth != width) { m_boxWidth = width; emit boxWidthChanged(); }
    }
    const auto anchor = m_window->property("panel").toBool() ? m_panelAnchor : m_anchor;
    const int x = qBound(0, qRound(anchor.x() * area.width()) - m_window->width()/2, qMax(0, area.width()-m_window->width()));
    const int y = qBound(0, qRound(anchor.y() * area.height()), qMax(0, area.height()-qMax(m_roomNeeded, m_window->height())));
    if (m_room != area.height() - y) { m_room = area.height() - y; emit roomChanged(); }
    if (window && QGuiApplication::platformName() == u"wayland") {
        const auto origin = area.topLeft() - screen->geometry().topLeft();
        auto* layer = LayerShellQt::Window::get(window);
        auto offset = QHighDpi::toNativeLocalPosition(QPoint(x,y) + origin, window);
        layer->setMargins(QMargins(offset.x(), offset.y(), 0, 0));
    } else m_window->setPosition(area.topLeft() + QPoint(x,y));
}

void App::wake()
{
    if (!m_window) return;
    if (m_window->property("layerWindow").toBool() && !m_window->isActive()) {
        auto* layer = LayerShellQt::Window::get(m_window);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    }
    m_window->requestActivate();
    QTimer::singleShot(0, m_window, [this] {
        if (!m_window->isVisible()) return;
        if (!m_window->isActive() && !m_window->property("receivedFocus").toBool()) {
            m_window->requestActivate();
            m_window->update();
        }
    });
}
void Placement::resized() { if (m_window) placeOn(m_window->screen()); }
void Placement::keepHere() { ini::Store::of(m_stateFile).setValue(m_group+u"/Anchor"_s, m_anchor); }
void Placement::enterPanel(QScreen* screen)
{
    m_panel = true;
    m_panelSize = ini::Store::of(m_stateFile).value(m_group+u"/PanelSize"_s, QSize(1160,760)).toSize();
    m_panelFilled = m_defaultPanelFilled;
    emit panelFilledChanged();
    placePanelOn(screen);
}
void Placement::placePanelOn(QScreen* screen)
{
    if (!screen || !m_window) return;
    m_window->resize(m_panelFilled ? screen->availableSize() : m_panelSize.boundedTo(screen->availableSize()));
    placeOn(screen);
}
void Placement::leavePanel()
{
    if (!m_panelFilled && m_window) ini::Store::of(m_stateFile).setValue(m_group+u"/PanelSize"_s, m_window->size());
    m_panel = m_panelFilled = false;
    emit panelFilledChanged();
}
void App::hideClipboard(bool) { if (m_clipWindow) m_clipWindow->hide(); }
void App::activateClipboard() { if (m_clipWindow) m_clipWindow->requestActivate(); }
void App::engageClipboard() { activateClipboard(); }
void App::clipboardPinnedChanged() { if (m_clipWindow) applyLayer(m_clipWindow, m_clipboard->pinned()); }

void App::showClipboard()
{
    if (!m_clipQml) {
        m_clipQml = std::make_unique<QQmlApplicationEngine>();
        m_clipQml->addImageProvider(u"fileicon"_s, new FileIconProvider);
        m_clipFrame = std::make_unique<WindowFrame>(false);
        m_clipPlacement = std::make_unique<Placement>(statePath(), u"Clipboard"_s);
        m_clipQml->setInitialProperties({{u"clipboard"_s, QVariant::fromValue(m_clipboard.get())},
            {u"frame"_s, QVariant::fromValue(m_clipFrame.get())}, {u"placement"_s, QVariant::fromValue(m_clipPlacement.get())}});
        m_clipQml->loadFromModule(u"WinShun"_s, u"ClipboardWindow"_s);
        m_clipWindow = qobject_cast<QQuickWindow*>(m_clipQml->rootObjects().value(0));
        if (!m_clipWindow) { m_clipQml.reset(); return; }
        m_clipFrame->setWindow(m_clipWindow);
        m_clipPlacement->setWindow(m_clipWindow);
        m_clipboard->setWindow(m_clipWindow);
        applyLayer(m_clipWindow, true);
        connect(m_clipWindow, &QWindow::visibleChanged, m_clipboard.get(), &Clipboard::setActive);
    }
    if (m_clipWindow->isVisible()) { m_clipWindow->hide(); return; }
    m_clipPlacement->placeOn(activeOutput());
    m_clipWindow->show();
    m_clipWindow->requestActivate();
}

void FilePreview::setTextExtensions(QStringList value) { m_textExtensions = std::move(value); }
}
