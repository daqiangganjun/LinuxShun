// Wayland 窗口提交首帧后才出现，不需要先隐身再揭开。
#include "DialogBarVisibility.h"
#include <QEvent>

namespace ws {
void DialogBarVisibility::setWindow(QQuickWindow* window)
{
    m_window=window;
    window->installEventFilter(this);
}
bool DialogBarVisibility::eventFilter(QObject* watched,QEvent* event)
{
    if (watched==m_window && event->type()==QEvent::Close) {
        event->ignore();
        hide();
        return true;
    }
    return QObject::eventFilter(watched,event);
}
void DialogBarVisibility::show(HWND,bool)
{
    if (!m_window || m_window->isVisible()) return;
    m_window->show();
    QMetaObject::invokeMethod(m_window,"presentNumberHints");
}
void DialogBarVisibility::hide() { if (m_window) m_window->hide(); }
bool DialogBarVisibility::isRevealed() const { return m_window && m_window->isVisible(); }
}
