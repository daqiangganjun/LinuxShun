#include "CountdownWindow.h"
#include "LayerImage.h"
#include <QKeyEvent>
#include <QMouseEvent>

namespace ws::capture {
namespace {
class Countdown : public LayerImage {
public:
    explicit Countdown(std::function<void()> cancel) : LayerImage(true), cancel(std::move(cancel))
    {
        if (layered)
            desktop::get<desktop::Overlays>().change(this, [](desktop::Role& role) {
                role.scope = QStringLiteral("linuxshun-countdown");
                role.keys = desktop::Role::OnDemand;
            });
    }
    void mousePressEvent(QMouseEvent*) override { cancel(); }
    void keyPressEvent(QKeyEvent* event) override { if (event->key() == Qt::Key_Escape) cancel(); }
    std::function<void()> cancel;
};
}
CountdownWindow::CountdownWindow(const QRect& work, const QColor& fill, qreal radius, std::function<void()> clicked)
    : m_clicked(std::move(clicked)), m_fill(fill.isValid() ? fill : QColor(0x0F, 0x6C, 0xBD)), m_radius(radius), m_work(work)
{
    m_dpr = nearest(currentOutputs(), work.center()).scale;
    m_hwnd = reinterpret_cast<HWND>(new Countdown(m_clicked));
}
CountdownWindow::~CountdownWindow() { delete reinterpret_cast<Countdown*>(m_hwnd); }
#include "countdownPaint.inc"
void CountdownWindow::draw()
{
    auto* window = reinterpret_cast<Countdown*>(m_hwnd);
    window->image = picture(m_seconds, m_fill, m_radius, m_dpr);
    m_rect = QRect({}, window->image.size());
    m_rect.moveTopRight(m_work.topRight() + QPoint(-16, 16) * m_dpr);
    window->place(m_rect.topLeft(), true);
    window->show();
}
}
