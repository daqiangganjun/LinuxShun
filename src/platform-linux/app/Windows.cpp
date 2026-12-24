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
    setProperty("dragAvailable", false);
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
    if (event->type() == QEvent::MouseMove) {
        m_pointer = static_cast<QMouseEvent*>(event)->position();
        emit pointerChanged();
    }
    return QObject::eventFilter(watched, event);
}

void WindowFrame::addDragArea(QQuickItem*) { unsupported("WindowFrame::addDragArea"); }
void WindowFrame::addControl(QQuickItem* item) { m_controls.append(item); }
void WindowFrame::addPopup(QQuickItem* item) { m_popups.append(item); }
void WindowFrame::addHandle(QQuickItem*) { unsupported("WindowFrame::addHandle"); }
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
    if (on) unsupported("WindowFrame::setBrowserNavigation");
}

Placement::Placement(QString state, QString group, QObject* parent)
    : QObject(parent), m_stateFile(std::move(state)), m_group(std::move(group)), m_anchor(0.5, 0.2)
{
    setProperty("persistenceAvailable", false);
    if (!m_stateFile.isEmpty()) unsupported("Placement::persistGeometry");
    m_room = QGuiApplication::primaryScreen()->availableGeometry().height();
}
Placement::~Placement() = default;
void Placement::setWindow(QWindow* window) { m_window = window; }
bool Placement::eventFilter(QObject* watched, QEvent* event) { return QObject::eventFilter(watched, event); }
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
    if (m_window)
        m_window->setPosition(m_window->screen()->availableGeometry().center() - QRect({}, m_window->size()).center());
}
void Placement::moveHome()
{
    if (m_window) {
        auto area = m_window->screen()->availableGeometry();
        m_window->setPosition(area.left() + (area.width() - m_window->width()) * m_anchor.x(), area.top() + area.height() * m_anchor.y());
    }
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
void Placement::resetWidth() { m_boxWidth = 0; emit boxWidthChanged(); }
void Placement::restoreDraggedPosition() { unsupported("Placement::restoreDraggedPosition"); }

PopupReveal::PopupReveal(QObject* parent) : QObject(parent) {}
PopupReveal::~PopupReveal() = default;
void PopupReveal::show() { if (m_window) m_window->show(); }
void PopupReveal::prewarm() { unsupported("PopupReveal::prewarm"); }

OpeningKeys::OpeningKeys(QObject* parent) : QObject(parent) { unsupported("OpeningKeys::OpeningKeys"); }
OpeningKeys::~OpeningKeys() = default;
bool OpeningKeys::nativeEventFilter(const QByteArray&, void*, qintptr*) { unsupported("OpeningKeys::nativeEventFilter"); return false; }
FileDropTarget::FileDropTarget(QObject* parent) : QObject(parent) { unsupported("FileDropTarget::FileDropTarget"); }
FileDropTarget::~FileDropTarget() = default;
bool FileDropTarget::linksSupported() const { return false; }
bool FileDropTarget::nativeEventFilter(const QByteArray&, void*, qintptr*) { unsupported("FileDropTarget::nativeEventFilter"); return false; }

namespace win {
void setCloaked(QWindow*, bool) { unsupported("win::setCloaked"); }
bool nativeWindowCorners() { return false; }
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
    m_window = value;
    emit windowChanged();
}

void OpeningKeys::setActive(bool value)
{
    if (value) unsupported("OpeningKeys::setActive");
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
