#include "PinKeyCard.h"
#include "LayerImage.h"

using namespace Qt::StringLiterals;
namespace ws::capture {
namespace {
#include "cardPaint.inc"

PinKeyCard::~PinKeyCard() { LayerImage::retire(reinterpret_cast<LayerImage*>(m_hwnd)); }

bool PinKeyCard::show(const std::vector<PinKeyRow>& rows, const QRect& work, const QRect& avoid, double dpr, const Look& look)
{
    m_rect = pinKeyCardPlace(cardSize(rows, dpr, look), work, avoid, px(16, dpr), px(12, dpr));
    if (rows.empty() || m_rect.isEmpty()) {
        hide();
        return false;
    }
    if (!m_hwnd)
        m_hwnd = reinterpret_cast<HWND>(new LayerImage);
    auto* window = reinterpret_cast<LayerImage*>(m_hwnd);
    const int margin = shadowMargin(dpr);
    window->image = picture(rows, dpr, look);
    window->place(m_rect.topLeft() - QPoint(margin, margin), true);
    window->showFor(QGuiApplication::focusWindow());
    return true;
}
void PinKeyCard::hide()
{
    if (m_hwnd)
        reinterpret_cast<LayerImage*>(m_hwnd)->hide();
}
bool PinKeyCard::visible() const { return m_hwnd && reinterpret_cast<LayerImage*>(m_hwnd)->isVisible(); }
}
