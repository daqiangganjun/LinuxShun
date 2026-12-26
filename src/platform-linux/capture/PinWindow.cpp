#include "PinWindow.h"
#include "LayerImage.h"
#include "Jobs.h"
#include "Clipboard.h"
#include "PinHistory.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <chrono>

namespace ws::capture {
namespace {
#include "pinTimes.inc"
#include "pinFade.inc"
#include "pinPaint.inc"

qint64 steadyNowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}

class PinSurface : public LayerImage {
public:
    explicit PinSurface(PinWindow& pin) : LayerImage(true), p(pin)
    {
        timer.setSingleShot(true);
        connect(&timer, &QTimer::timeout, this, [this] { p.hintTick(); });
        setTitle(QStringLiteral("LinuxShun 贴图"));
        setCursor(Qt::SizeAllCursor);
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { stopDrag(false); });
    }
    QTimer timer;
private:
    PinWindow& p;
    std::unique_ptr<LayerImage> preview;
    QPointF dragBase;
    std::vector<Output> dragScreens;
    QPoint previewOrigin;
    int zoomStepsPending = 0;
    QPoint zoomAt;
    bool zoomQueued = false;

    // 固定抓取鼠标的表面，只移动无输入预览。释放时再将原窗口移到目标屏。
    void stopDrag(bool apply)
    {
        p.m_dragging = false;
        dragScreens.clear();
        if (!preview)
            return;
        preview.reset();
        alpha = p.m_opacity;
        update();
        if (apply)
            p.moveTo(previewOrigin);
    }

    QPoint pixel(QPointF position) const
    {
        if (p.m_host.cursor)
            return p.m_host.cursor();
        return p.windowRect().topLeft() + (position * scale).toPoint();
    }
    void input(PinInput kind)
    {
        if (p.m_host.input)
            p.m_host.input(&p, kind);
    }
    void menu(QPoint at)
    {
        if (p.m_host.menu)
            p.m_host.menu(&p, {at.x(), at.y()});
    }
    bool event(QEvent* event) override
    {
        if (!p.m_hwnd)
            return LayerImage::event(event);
        switch (event->type()) {
        case QEvent::UngrabMouse:
        case QEvent::Hide:
            p.lostSelection();
            stopDrag(false);
            p.m_closePressed = p.m_menuPressed = false;
            break;
        case QEvent::Close:
            p.close();
            return true;
        case QEvent::FocusIn:
        case QEvent::FocusOut:
            if (p.m_host.focus)
                p.m_host.focus(&p, event->type() == QEvent::FocusIn, false);
            break;
        case QEvent::Leave:
            if (!p.m_dragging) {
                p.m_closeCorner = Corner::None;
                p.m_tracking = p.m_closeHot = p.m_menuHot = false;
                p.render();
            }
            break;
        default: break;
        }
        return LayerImage::event(event);
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        const QPoint at = pixel(e->position());
        input(PinInput::Press);
        if (e->button() != Qt::LeftButton)
            return;
        p.dismissAutoReadyPill();
        const bool direct = !p.m_textMode && p.canDirectSelect() && !e->modifiers().testFlag(Qt::AltModifier)
            && !p.closeButton().contains(at) && !p.menuButton().contains(at) && p.hitText(at);
        if (p.m_form == PinForm::Full && !p.startPicking(at, direct))
            return;
        p.clearSelection();
        dragScreens = currentOutputs();
        const auto& start = nearest(dragScreens, at);
        const auto offset = p.windowRect().topLeft() - start.pixels.topLeft();
        dragBase = start.logical.topLeft() + QPointF(offset.x() * double(start.logical.width()) / start.pixels.width(),
            offset.y() * double(start.logical.height()) / start.pixels.height());
        p.m_press = at;
        p.m_dragging = true;
        p.m_moved = false;
        p.m_grab = at - p.m_origin;
        p.m_resizeStart = p.pictureRect();
        p.m_closePressed = p.closeButton().contains(at);
        p.m_menuPressed = p.menuButton().contains(at);
        p.m_corner = cornerAt(p.pictureRect(), at, qRound(6 * scale));
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        const QPoint at = pixel(e->position());
        if (p.m_picking && (e->buttons() & Qt::LeftButton)) {
            p.updatePicking(at);
            return;
        }
        if (!p.m_dragging && p.canDirectSelect())
            setCursor(p.hitText(at) && !e->modifiers().testFlag(Qt::AltModifier) ? Qt::IBeamCursor : Qt::SizeAllCursor);
        if (p.m_dragging && !(e->buttons() & Qt::LeftButton))
            stopDrag(false);
        if (!p.m_dragging || p.m_closePressed || p.m_menuPressed) {
            p.updateCloseHover(at);
            return;
        }
        p.m_moved |= (at - p.m_press).manhattanLength() > qRound(3 * scale);
        // 自己摆不了位置的桌面由合成器移动窗口。
        if (!layered && p.m_moved && !(p.m_form == PinForm::Full && p.m_corner != Corner::None)) {
            p.m_dragging = false;
            startSystemMove();
            return;
        }
        if (p.m_form == PinForm::Full && p.m_corner != Corner::None) {
            const auto resized = resizeFromCorner(p.m_corner, p.m_resizeStart, p.fullSize(), at, p.minZoom(),
                maxZoom(p.fullSize(), p.kZoomBudget));
            p.m_origin = resized.origin;
            p.m_zoom = resized.zoom;
            p.render();
        } else if (p.m_moved || p.m_form == PinForm::Full) {
            const auto point = dragBase + e->position();
            const auto& target = *std::ranges::min_element(dragScreens, {}, [point](const Output& out) {
                const QRectF area = out.logical;
                return (point - QPointF(qBound(area.left(), point.x(), area.right()),
                    qBound(area.top(), point.y(), area.bottom()))).manhattanLength();
            });
            previewOrigin = target.pixels.topLeft() + target.local(point) - p.m_grab;
            if (p.m_form == PinForm::Edge)
                previewOrigin.setY(p.m_origin.y());
            if (!preview) {
                preview = std::make_unique<LayerImage>();
                preview->image = image;
                preview->alpha = p.m_opacity;
                alpha = 0;
                update();
            }
            preview->place(previewOrigin - QPoint(p.m_frame.margin(), p.m_frame.margin()), p.m_topmost, false);
            preview->show();
        }
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        input(PinInput::Release);
        const auto at = pixel(e->position());
        if (e->button() == Qt::LeftButton && !p.finishPicking())
            return;
        if (e->button() == Qt::RightButton) {
            menu(at);
        } else if (e->button() == Qt::MiddleButton) {
            p.m_form == PinForm::Full ? p.collapse(PinForm::Tile) : p.expand();
        } else if (e->button() == Qt::LeftButton && std::exchange(p.m_dragging, false)) {
            stopDrag(true);
            if (std::exchange(p.m_closePressed, false) && p.closeButton().contains(at))
                p.close();
            else if (std::exchange(p.m_menuPressed, false) && p.menuButton().contains(at))
                menu(at);
            else if (!p.m_moved && p.m_form != PinForm::Full)
                p.expand();
            else
                p.settleEdgeTab();
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton)
            return;
        if (p.m_textMode || (p.m_doubleClick == PinDoubleClick::None && p.canDirectSelect())) {
            if (auto line = pickedLineAt(p.m_lines, p.toImageF(pixel(e->position())), p.textHitPadding())) {
                p.m_picked = {*line};
                if (p.m_textMode)
                    p.copyPickedText();
                else
                    p.showPill(PinWindow::PillKind::SelectionHint);
                p.render();
            }
            return;
        }
        switch (p.m_doubleClick) {
        case PinDoubleClick::Reset: p.setZoom(p.m_fitZoom, pixel(e->position())); break;
        case PinDoubleClick::Close: p.close(); break;
        case PinDoubleClick::Collapse: p.collapse(PinForm::Tile); break;
        case PinDoubleClick::None: break;
        }
    }
    void wheelEvent(QWheelEvent* e) override
    {
        input(PinInput::Key);
        p.m_wheel += e->angleDelta().y();
        const int steps = p.m_wheel / 120;
        p.m_wheel %= 120;
        if (!steps)
            return;
        if (e->modifiers().testFlag(Qt::ControlModifier))
            p.setOpacity(nextOpacity(p.m_opacity, steps));
        else {
            zoomStepsPending += steps;
            zoomAt = pixel(e->position());
            if (!zoomQueued) {
                zoomQueued = true;
                QTimer::singleShot(16, this, [this] {
                    zoomQueued = false;
                    const auto steps = std::exchange(zoomStepsPending, 0);
                    if (p.m_hwnd && steps)
                        p.setZoom(nextZoom(p.m_zoom, steps, maxZoom(p.fullSize(), p.kZoomBudget), p.minZoom()), zoomAt);
                });
            }
        }
    }
    void keyPressEvent(QKeyEvent* e) override
    {
        int key = e->key();
        if (key < 128 && e->modifiers().testFlag(Qt::ShiftModifier)) {
            const int digit = QStringLiteral(")!@#$%^&*(").indexOf(QChar(key));
            if (digit >= 0)
                key = Qt::Key_0 + digit;
        }
        p.keyPressed(key, e->modifiers());
    }
};

#include "pinInit.inc"
#include "pinKept.inc"
    m_surface = std::make_unique<PinSurface>(*this);
    m_hwnd = reinterpret_cast<HWND>(m_surface.get());
    m_dpi = qRound(nearest(currentOutputs(), origin).scale * 96);
    updateFrame();
    render();
}

PinWindow::~PinWindow()
{
    *m_alive = false;
    cancelPendingScan();
    m_hwnd = nullptr;
    m_surface.reset();
}

#include "pinGeometry.inc"

QRect PinWindow::workAreaAt(QPoint point) const
{
    const auto o = nearest(currentOutputs(), point);
    return o.fromLogical(o.screen->availableGeometry());
}
QRect PinWindow::workArea() const { return workAreaAt(pictureRect().center()); }
QRect PinWindow::pillBounds() const { return workArea(); }

#include "pinFit.inc"

void PinWindow::render()
{
    if (!m_hwnd || shownImage().isNull())
        return;
    const QRect window = windowRect();
    if (window.size() != m_dibSize)
        m_surface->image = QImage(window.size(), QImage::Format_ARGB32_Premultiplied);
    m_dibSize = m_surface->image.size();
    m_bits = m_surface->image.bits();
    if (!m_bits)
        return;
    QImage& canvas = m_surface->image;
#include "pinRender.inc"

void PinWindow::updateCloseHover(QPoint cursor)
{
    const Corner corner = m_tracking ? m_closeCorner : entryCorner(pictureRect(), cursor);
    m_tracking = true;
#include "pinHints.inc"
    if (nextMs)
        m_surface->timer.start(int(*nextMs));
    else
        m_surface->timer.stop();
}

#include "pinHintTick.inc"

void PinWindow::present()
{
    if (!m_hwnd)
        return;
    m_surface->alpha = m_opacity;
    m_surface->place(windowRect().topLeft(), m_topmost);
    m_surface->setVisible(visibleNow());
    if (m_host.changed)
        m_host.changed(this);
}

#include "pinZoom.inc"

void PinWindow::moveTo(QPoint origin)
{
    if (origin == m_origin || !m_hwnd)
        return;
    m_origin = origin;
    const auto dpi = UINT(qRound(nearest(currentOutputs(), pictureRect().center()).scale * 96));
    if (std::exchange(m_dpi, dpi) != dpi) {
        updateFrame();
        render();
    } else {
        present();
        syncPills();
    }
}

#include "pinChange.inc"

void PinWindow::applyVisibility()
{
    if (m_hwnd)
        m_surface->setVisible(visibleNow());
    syncPills();
}

void PinWindow::setTopmost(bool on)
{
    m_topmost = on;
    present();
    syncPills();
}

#include "pinThrough.inc"

void PinWindow::applyClickThrough()
{
    if (m_hwnd)
        m_surface->setFlag(Qt::WindowTransparentForInput, m_clickThrough && !m_reachable);
}

#include "pinReach.inc"

void PinWindow::close()
{
    cancelTranslation();
    if (!m_hwnd)
        return;
    if (m_host.closing)
        m_host.closing(this);
    m_hwnd = nullptr;
    m_surface->hide();
    m_surface->timer.stop();
    m_hintPill.hide();
    m_textPill.hide();
    if (m_host.closed)
        m_host.closed(this);
}

#include "pinRotate.inc"
    m_encode = std::make_shared<EncodeJob>();
    dispatch(m_surface.get(), [image = m_image] { return PinHistory::encodePng(image); },
        [this, job = m_encode](QByteArray bytes) {
            job->bytes = std::move(bytes);
            finishEncode(job.get());
        });
}

#include "pinExpand.inc"

void PinWindow::refreshCursor()
{
    if (m_hwnd)
        m_surface->setCursor(m_textMode ? Qt::IBeamCursor : Qt::SizeAllCursor);
}

#include "pinText.inc"

int PinWindow::startPicking(QPoint at, bool direct)
{
#include "pinBoxPick.inc"
    if (direct) {
#include "pinDirectPick.inc"
    return 1;
}

int PinWindow::updatePicking(QPoint at)
{
#include "pinMovePick.inc"
    return 0;
}

int PinWindow::finishPicking()
{
#include "pinFinishPick.inc"
    return 1;
}

void PinWindow::lostSelection()
{
#include "pinLostPick.inc"
}

int PinWindow::keyPressed(int key, Qt::KeyboardModifiers modifiers)
{
    const auto action = m_keys.triggered(KeyContext::PinWindow, key, modifiers);
    if (!action && (key == Qt::Key_F1 || key == Qt::Key_Question)) {
        if (m_host.toggleHints)
            m_host.toggleHints(this);
        return 0;
    }
    if (m_host.input)
        m_host.input(this, PinInput::Key);
    if (action == KeyAction::PinTextPick && !ocrAvailable()) {
        if (m_host.ocr)
            m_host.ocr(this);
        return 0;
    }
#include "pinKeys.inc"
    if (key == Qt::Key_A && modifiers == Qt::ControlModifier && hasRecognizedLines()) {
        selectAllText();
        return 0;
    }
    const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const bool alt = modifiers.testFlag(Qt::AltModifier);
    constexpr int VK_ESCAPE = Qt::Key_Escape;
    const int wParam = key;
#include "pinExitPick.inc"
    const int step = modifiers.testFlag(Qt::ShiftModifier) ? 10 : 1;
    switch (key) {
    case Qt::Key_Left: moveTo(m_origin - QPoint(step, 0)); break;
    case Qt::Key_Right: moveTo(m_origin + QPoint(step, 0)); break;
    case Qt::Key_Up: moveTo(m_origin - QPoint(0, step)); break;
    case Qt::Key_Down: moveTo(m_origin + QPoint(0, step)); break;
    case Qt::Key_Equal: case Qt::Key_Plus: case Qt::Key_Minus:
        setZoom(nextZoom(m_zoom, key == Qt::Key_Minus ? -1 : 1, maxZoom(fullSize(), kZoomBudget), minZoom()), pictureRect().center());
        break;
    case Qt::Key_Menu:
        if (m_host.menu)
            m_host.menu(this, {m_origin.x(), m_origin.y()});
        break;
    case Qt::Key_Tab: showOtherSide(); break;
    }
    return 0;
}
}
