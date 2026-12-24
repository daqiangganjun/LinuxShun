#include "PinPill.h"
#include "LayerImage.h"

namespace ws::capture {
namespace {
#include "pillPaint.inc"

PinPill::~PinPill() { destroy(); }

void PinPill::destroy()
{
    delete reinterpret_cast<LayerImage*>(std::exchange(m_hwnd, nullptr));
}

void PinPill::show(HWND, bool topmost, const QString& text, const QRect& body, double dpr, const Look& look, int alpha)
{
    if (!m_hwnd)
        m_hwnd = reinterpret_cast<HWND>(new LayerImage);
    auto* window = reinterpret_cast<LayerImage*>(m_hwnd);
    m_body = body;
    const int margin = shadowMargin(dpr);
    window->image = picture(text, dpr, look);
    window->place(body.topLeft() - QPoint(margin, margin), topmost);
    setAlpha(alpha);
    window->show();
}

void PinPill::setAlpha(int alpha)
{
    if (auto* window = reinterpret_cast<LayerImage*>(m_hwnd)) {
        window->alpha = alpha / 255.;
        window->update();
    }
}
void PinPill::hide()
{
    if (m_hwnd)
        reinterpret_cast<LayerImage*>(m_hwnd)->hide();
}
bool PinPill::visible() const { return m_hwnd && reinterpret_cast<LayerImage*>(m_hwnd)->isVisible(); }
}
