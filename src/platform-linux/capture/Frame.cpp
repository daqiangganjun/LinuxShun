#include "SystemTheme.h"
#include "WindowFrame.h"
#include "UiFont.h"
#include "FontFile.h"
#include "../BundledFont.h"
#include "platform/WindowEffects.h"
#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>

using namespace Qt::StringLiterals;
namespace ws {
#include "captureFonts.inc"

WindowFrame::WindowFrame(bool own, QObject* parent) : QObject(parent), m_ownFrame(own) {}
WindowFrame::~WindowFrame() = default;
void WindowFrame::setNoActivate(bool on) { m_noActivate = on; }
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
    if (event->type() == QEvent::Leave || event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) {
        m_pointer = {-1, -1};
        emit pointerChanged();
    }
    if (m_window && m_window->property("capturePanel").toBool()) {
        auto* layer = LayerShellQt::Window::get(m_window);
        if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::UngrabMouse)
            m_window->setProperty("movingPanel", false);
        if (event->type() == QEvent::MouseMove && m_window->property("movingPanel").toBool()) {
            auto delta = static_cast<QMouseEvent*>(event)->position().toPoint() - m_window->property("panelStart").toPoint();
            const auto area = m_window->screen()->geometry();
            m_window->setProperty("centerFileOcr", false);
            auto pos = layer->margins();
            pos.setLeft(std::clamp(pos.left() + delta.x(), 0, std::max(0, area.width() - m_window->width())));
            pos.setTop(std::clamp(pos.top() + delta.y(), 0, std::max(0, area.height() - m_window->height())));
            layer->setMargins(pos);
            return true;
        }
    }
    if (event->type() == QEvent::MouseMove) {
        m_pointer = static_cast<QMouseEvent*>(event)->position();
        emit pointerChanged();
    }
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonDblClick)
        return false;
    auto* mouse = static_cast<QMouseEvent*>(event);
    const auto pos = mouse->position();
    auto hit = [&](const auto& list) {
        return std::ranges::any_of(list, [&](const auto& item) {
            return item && item->isVisible() && item->contains(item->mapFromScene(pos));
        });
    };
    if (mouse->button() != Qt::LeftButton || hit(m_popups) || hit(m_controls))
        return false;
    if (!m_fixedSize && (m_resizable || m_ownFrame)) {
        Qt::Edges edges;
        if (pos.x() < 5) edges |= Qt::LeftEdge;
        if (pos.y() < 5) edges |= Qt::TopEdge;
        if (pos.x() > m_window->width() - 5) edges |= Qt::RightEdge;
        if (pos.y() > m_window->height() - 5) edges |= Qt::BottomEdge;
        if (edges)
            return m_window->startSystemResize(edges);
    }
    if (hit(m_dragAreas) || hit(m_dragHandles)) {
        if (event->type() == QEvent::MouseButtonDblClick) {
            emit doubleClicked();
            return true;
        }
        if (m_window->property("capturePanel").toBool()) {
            m_window->setProperty("movingPanel", true);
            m_window->setProperty("panelStart", pos.toPoint());
            return true;
        }
        return m_window->startSystemMove();
    }
    return false;
}

void WindowFrame::addDragArea(QQuickItem* item) { m_dragAreas.append(item); }
void WindowFrame::addControl(QQuickItem* item) { m_controls.append(item); }
void WindowFrame::addPopup(QQuickItem* item) { m_popups.append(item); }
void WindowFrame::addHandle(QQuickItem* item) { m_handles.append(item); }
qreal WindowFrame::resizeMargin(qreal scale) const { return m_fixedSize ? 0 : 5 / scale; }
QRect WindowFrame::availableArea(QQuickItem* item) const
{
    return (item && item->window() ? item->window()->screen() : QGuiApplication::primaryScreen())->availableGeometry();
}
void WindowFrame::afterNextFrame()
{
    if (auto* quick = qobject_cast<QQuickWindow*>(m_window.data())) {
        connect(quick, &QQuickWindow::frameSwapped, this, &WindowFrame::frameShown, Qt::SingleShotConnection);
        quick->update();
    }
}
void WindowFrame::setBrowserNavigation(bool on) { m_browserNavigation = on; }
void WindowFrame::setFixedSize(bool on) { m_fixedSize = on; }
namespace win {
bool nativeWindowCorners() { return false; }
static bool round = true;
bool roundedCorners() { return round; }
bool setRoundedCorners(bool on) { return std::exchange(round, on) != on; }
bool nativeBorder(WindowShadow) { return false; }
bool backdropSupported() { return false; }
bool materialsEnabled() { return false; }
bool energySaverOn() { return false; }
void setBackdropMaterial(BackdropMaterial) { SystemTheme::setBackdropAvailable(false); }
}
}
