#include "WaylandOverlay.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include "desktop/Session.h"
#include "WindowDecor.h"
#include <QWidget>
#include <QScopedValueRollback>
#include <QQuickItem>
#include "Jobs.h"
#include "QrCode.h"
#include "CaptureOcr.h"
#include "RoundedCorners.h"
#include "DiagnosticLog.h"
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QMouseEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::capture {
using Action = CaptureSession::Action;

WaylandOverlay::WaylandOverlay(Capture& owner) : c(owner)
{
    c.m_session.mapInput = [this](int index, QPointF local) -> CaptureSession::Input {
        if (index < 0 || index >= int(outputs.size()))
            return {-1, {}};
        const QPointF pos = outputs[index].logical.topLeft() + local;
        for (int i = 0; i < int(outputs.size()); ++i) {
            const auto& r = outputs[i].logical;
            if (pos.x() >= r.left() && pos.y() >= r.top() && pos.x() < r.x() + r.width() && pos.y() < r.y() + r.height())
                return {i, outputs[i].local(pos)};
        }
        return {index, outputs[index].local(pos)};
    };
    watchdog.setInterval(50);
    connect(&watchdog, &QTimer::timeout, this, &WaylandOverlay::check);
    auto& session = desktop::get<desktop::Session>();
    connect(&session, &desktop::Session::lockedChanged, this, &WaylandOverlay::lockChanged);
    connect(&session, &desktop::Session::deactivated, this, &WaylandOverlay::abort);
    connect(&session, &desktop::Session::sleeping, this, &WaylandOverlay::abort);
}

bool WaylandOverlay::locked() const { return desktop::get<desktop::Session>().locked(); }

void WaylandOverlay::lockChanged(bool on)
{
    if (on)
        abort();
}

void Capture::cancelAll()
{
    if (m_recorder && m_recorder->active())
        m_recorder->finish();
    if (m_long && m_long->running())
        m_long->finish();
    cancelCountdown();
    platform->cancelPending();
    if (m_state == Capture::State::Showing || m_state == Capture::State::Waiting)
        finish(Action::Cancel, -1, {});
}

void WaylandOverlay::abort()
{
    cancelled = true;
    if (c.m_state == Capture::State::ChoosingSave) {
        if (auto* modal = QApplication::activeModalWidget())
            modal->close();
    }
    c.cancelAll();
}

void WaylandOverlay::topologyChanged()
{
    abort();
}

bool WaylandOverlay::cancelPending()
{
    if (freezing)
        cancelled = true;
    return freezing;
}

bool WaylandOverlay::deferQuick(Capture::QuickPurpose purpose)
{
    if (!freezing)
        return false;
    if (purpose == c.m_quickPurpose)
        cancelled = true;
    else
        c.m_quickPurpose = purpose;
    return true;
}

bool WaylandOverlay::grab()
{
    if (locked() || QGuiApplication::platformName() != u"wayland") {
        if (c.m_callbacks.cannotShow)
            c.m_callbacks.cannotShow(locked() ? u"Session locked"_s : tr("当前会话不支持屏幕截图，请在 Wayland 桌面会话中使用。"));
        return false;
    }
    c.m_session.setOcrAvailable(CaptureOcr::available());
    dismissFading();
    QScopedValueRollback guard(freezing, true);
    cancelled = false;
    waitingPointer = false;
    ++generation;
    const auto visible = QGuiApplication::topLevelWindows();
    const bool hide = std::ranges::none_of(visible, [](QWindow* w) { return w->isVisible(); });
    QString reason;
    if (!freeze(outputs, c.m_includeCursor, reason, hide) || cancelled) {
        if (!reason.isEmpty() && !cancelled && c.m_callbacks.cannotShow)
            c.m_callbacks.cannotShow(reason);
        outputs.clear();
        explicitPath.clear();
        if (c.m_callbacks.ended)
            c.m_callbacks.ended();
        return false;
    }
    grabbed = c.m_clock.nsecsElapsed() / 1e6;
    if (c.m_rebuild.isActive() || c.m_overlays.size() != outputs.size()) {
        c.m_rebuild.stop();
        c.destroyOverlays();
    }
    c.m_shots.clear();
    for (auto& o : outputs)
        c.m_shots.push_back({reinterpret_cast<HMONITOR>(o.screen.data()), o.pixels, std::move(o.image)});
    return true;
}

std::vector<QRect> WaylandOverlay::snapshot()
{
    active = {};
    return windows.snapshot(outputs, &active);
}

// 系统关掉动画（动画速度调到“立即”）时直接出现和消失。
static bool fades()
{
    if (qEnvironmentVariableIsSet("QT_QUICK_DISABLE_ANIMATIONS")) return false;
    // 不能定位窗口的桌面走普通窗口，不做淡出。
    if (!(desktop::get<desktop::Overlays>().features() & desktop::Overlays::Position)) return false;
    const QSettings look(QStandardPaths::locate(QStandardPaths::GenericConfigLocation, u"kdeglobals"_s), QSettings::IniFormat);
    return look.value(u"KDE/AnimationDurationFactor"_s, 1.0).toDouble() > 0;
}

// 等合成器撤下，紧接着的取屏才不会拍到残留的压暗层。
void WaylandOverlay::dismissFading()
{
    ++fadeTurn;
    if (fading.isEmpty()) return;
    for (const auto& window : std::exchange(fading, {}))
        if (window) window->hide();
    if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        wl_display_roundtrip(wayland->display());
}

static void finishWarm(QQuickWindow* window)
{
    if (!window->property("warmingLayer").toBool()) return;
    window->setProperty("warmingLayer",false);
    window->hide();
    desktop::get<desktop::Overlays>().change(window, [](desktop::Role& role) {
        role.offset = {};
        role.anchors = Qt::LeftEdge | Qt::RightEdge | Qt::TopEdge | Qt::BottomEdge;
        role.level = desktop::Role::Overlay;
        role.activate = true;
    });
}

void WaylandOverlay::prepare(QQuickWindow* w, QScreen* screen, CaptureScreen* model, bool warm)
{
    // 淡出时遮罩只剩压暗层，需要透明通道；建窗之后改不了。
    if (!w->handle()) {
        auto format = w->format();
        format.setAlphaBufferSize(8);
        w->setFormat(format);
    }
    w->resize(screen->size());
    auto& overlays = desktop::get<desktop::Overlays>();
    overlays.change(w, [](desktop::Role& role) {
        role.scope = desktop::Role::still();
        role.level = desktop::Role::Overlay;
        role.anchors = Qt::LeftEdge | Qt::RightEdge | Qt::TopEdge | Qt::BottomEdge;
        role.reserve = -1;
        role.keys = desktop::Role::None;
    }, screen);
    w->installEventFilter(this);
    if (auto* box = w->findChild<QQuickItem*>(u"captureSizeBox"_s))
        connect(box, SIGNAL(measuredChanged()), this, SLOT(refreshSize()));
    // 不能定位的桌面做不了屏外预热，窗口会直接露出来。
    if (!warm || !(overlays.features() & desktop::Overlays::Position)) return;
    if (qApp->property("standaloneCapture").toBool()) {
        model->setGeometry(QRect({},screen->size()*decor::screenScale(screen)),decor::screenScale(screen),screen->size());
        w->contentItem()->polish();
        if (w->grabWindow().isNull()) qInfo("Hidden overlay initialized without a rendered frame");
        return;
    }
    // 常驻插件预先走一次真实的交换链。只用合成纹理，背景层移出输出，不请求输入。
    model->setGeometry(QRect({}, screen->size()*decor::screenScale(screen)),decor::screenScale(screen),screen->size());
    QImage stub(32,32,QImage::Format_ARGB32_Premultiplied);
    stub.fill(Qt::transparent);
    model->setImage(stub);
    w->setProperty("warmingLayer",true);
    overlays.change(w, [w](desktop::Role& role) {
        role.activate = false;
        role.level = desktop::Role::Background;
        role.anchors = Qt::TopEdge | Qt::LeftEdge;
        role.offset = {0, -w->height() - 4096};
    });
    connect(w, &QQuickWindow::frameSwapped, w, [w,model] {
        if (!w->property("warmingLayer").toBool()) return;
        finishWarm(w);
        model->setImage({});
        if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) qInfo("Capture overlay prepared");
    },Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    w->show();
}

void WaylandOverlay::refreshSize()
{
    if (c.m_session.sizeEditing() && sender()->property("selectedHere").toBool())
        QMetaObject::invokeMethod(sender(), "load");
}

void WaylandOverlay::geometry(CaptureScreen* model, QQuickWindow* w)
{
    const auto& o = outputs.at(model->index());
    w->resize(o.logical.size());
    model->setGeometry(o.pixels, o.scale, o.logical.size());
    model->setWorkArea(o.fromLogical(o.screen->availableGeometry()));
}

QRect WaylandOverlay::whole(bool window)
{
    if (window) {
        for (const auto& o : outputs)
            if (!active.isEmpty() && o.pixels.contains(active))
                return active;
    } else if (outputs.size() == 1) {
        return outputs.front().pixels;
    } else {
        waitingPointer = true;
    }
    return {};
}

void WaylandOverlay::dispatchWhole()
{
    const auto action = std::exchange(c.m_wholeAfter, std::nullopt);
    const auto epoch = generation;
    if (action) {
        QTimer::singleShot(0, this, [this, epoch, action] {
            if (epoch == generation && displayed && c.m_session.hasSelection())
                c.m_session.act(int(*action == Action::Save && !explicitPath.isEmpty() ? Action::SavePrevious : *action));
        });
    }
}

void WaylandOverlay::begin()
{
    for (const auto& overlay : c.m_overlays)
        if (overlay.window) finishWarm(overlay.window);
    displayed = true;
    current = -1;
    lost.invalidate();
    built = c.m_clock.nsecsElapsed() / 1e6;
    firstFrames.fill(0.0, qsizetype(outputs.size()));
    c.m_reported = false;
    watchdog.start();
    focus(0);
}

void WaylandOverlay::show(QQuickWindow* w, CaptureScreen* model)
{
    dismissFading();
    geometry(model, w);
    w->setFlag(Qt::WindowTransparentForInput, false);
    QMetaObject::invokeMethod(w, "prepareShow", fades());
    w->show();
    w->update();
}

void WaylandOverlay::focus(int index)
{
    if (index == current)
        return;
    current = index;
    for (const auto& o : c.m_overlays) {
        if (o.window)
            desktop::get<desktop::Overlays>().change(o.window, [&](desktop::Role& role) {
                role.keys = o.model->index() == index ? desktop::Role::Exclusive : desktop::Role::None;
            });
    }
}

void WaylandOverlay::withdraw(std::optional<Action> action)
{
    if (displayed)
        qInfo("Capture overlay withdrawn");
    displayed = false;
    waitingPointer = false;
    ++generation;
    watchdog.stop();
    focus(-1);
    // 长截图、录屏、延时和拼接接下来还要取屏，遮罩必须马上撤掉。
    const bool fade = action && *action != Action::Long && *action != Action::Record && *action != Action::Delay
        && *action != Action::Collage && !interrupted() && fades();
    if (!fade) dismissFading();
    for (auto& o : c.m_overlays) {
        if (o.window && fade && o.window->isVisible()) {
            o.window->setFlag(Qt::WindowTransparentForInput, true); // 淡出时点击落到下面
            QMetaObject::invokeMethod(o.window, "fadeOut");
            fading.append(o.window.data());
        } else if (o.window && !fading.contains(o.window.data()))
            o.window->hide();
        o.cloaked = false;
    }
    if (fade)
        QTimer::singleShot(110, this, [this, turn = ++fadeTurn] {
            if (turn == fadeTurn) dismissFading();
        });
    if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        wl_display_flush(wayland->display());
}

void WaylandOverlay::check()
{
    if (!displayed)
        return;
    const bool valid = !locked() && c.m_overlays.size() == outputs.size() &&
        std::ranges::all_of(c.m_overlays, [](const auto& o) {
            return o.screen && o.window && o.window->isVisible() && o.window->isExposed()
                && o.window->size() == o.screen->size() && qAbs(o.window->devicePixelRatio() - o.model->dpr()) < 0.02;
        });
    // 抢不到键盘的桌面（GNOME 可能不给焦点）不按失焦撤掉浮层，点一下即可获得焦点。
    const bool focused = !(desktop::get<desktop::Overlays>().features() & desktop::Overlays::TakeKeys)
        || (QGuiApplication::applicationState() == Qt::ApplicationActive
            && std::ranges::any_of(c.m_overlays, [](const auto& o) { return o.window && o.window->isActive(); }));
    if (valid && focused && c.m_reported) {
        lost.invalidate();
        return;
    }
    if (!lost.isValid())
        lost.start();
    if (lost.elapsed() > (c.m_reported ? 450 : 1800)) {
        qWarning() << "Capture watchdog cancelled overlay" << valid << focused << c.m_reported;
        for (const auto& o : c.m_overlays)
            if (o.window && o.screen)
                qWarning() << "Overlay state" << o.window->isExposed() << o.window->size() << o.screen->size()
                           << o.window->devicePixelRatio() << o.model->dpr();
        abort();
    }
}

void WaylandOverlay::movePointer(QPoint pixel)
{
    for (int i = 0; i < int(outputs.size()); ++i) {
        const auto& o = outputs[i];
        if (!o.pixels.contains(pixel))
            continue;
        const auto local = pixel - o.pixels.topLeft();
        QCursor::setPos(o.screen, o.logical.topLeft() + QPoint(qRound(local.x() * o.logical.width() / double(o.pixels.width())),
            qRound(local.y() * o.logical.height() / double(o.pixels.height()))));
        c.m_session.pointerMove(i, local, QGuiApplication::keyboardModifiers());
        break;
    }
}

bool WaylandOverlay::eventFilter(QObject* watched, QEvent* event)
{
    if (!displayed)
        return false;
    const auto it = std::ranges::find_if(c.m_overlays, [=](const auto& o) { return o.window == watched; });
    if (it == c.m_overlays.end())
        return false;
    const int index = it->model->index();
    if (event->type() == QEvent::Close) {
        abort();
        return true;
    }
    if (event->type() == QEvent::Enter || event->type() == QEvent::MouseButtonPress) {
        focus(index);
        if (waitingPointer) {
            waitingPointer = false;
            if (event->type() == QEvent::Enter && c.m_session.selectGlobal(outputs[index].pixels))
                dispatchWhole();
            else
                c.m_wholeAfter.reset();
        }
    }
    return false;
}

bool WaylandOverlay::frame(QQuickWindow* window)
{
    if (!displayed || !window->isVisible() || !window->isExposed())
        return false;
    for (const auto& overlay : c.m_overlays)
        if (overlay.window == window)
            firstFrames[overlay.model->index()] = c.m_clock.nsecsElapsed() / 1e6;
    return true;
}

void WaylandOverlay::report()
{
    // 首帧到齐后才开始计算键盘焦点的等待时间。
    lost.start();
    const double total = c.m_clock.nsecsElapsed() / 1e6;
    if (timings.size() >= 128)
        timings.removeFirst();
    timings.append({grabbed, built - grabbed, total - built, total});
    QJsonArray outputs;
    for (double ms : firstFrames)
        outputs.append(ms);
    const QJsonObject sample{{u"grab"_s, grabbed}, {u"build"_s, built - grabbed}, {u"first"_s, total - built},
        {u"total"_s, total}, {u"outputs"_s, outputs}};
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED"))
        qInfo() << "Capture presented" << std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    qInfo().noquote() << "Capture latency" << QJsonDocument(sample).toJson(QJsonDocument::Compact);
}

QRect WaylandOverlay::countdownArea()
{
    const auto monitor = QGuiApplication::screenAt(QCursor::pos());
    for (const auto& out : currentOutputs())
        if (out.screen == (monitor ? monitor : QGuiApplication::primaryScreen()))
            return out.fromLogical(out.screen->availableGeometry());
    return {};
}

void WaylandOverlay::render(QImage image, std::optional<annot::Project> pending, int radius, Action action,
    QPoint origin, QString id, QString path, double dpr, QRect rect, Capture::Callbacks::Read read)
{
    const bool file = std::exchange(copyAsFile, false);
    struct Result { QImage image; QByteArray project; };
    dispatch(this, [image, pending, radius]() mutable {
        QByteArray packed;
        if (pending) {
            annot::Compositor compositor;
            image = compositor.exportImage(pending->doc, pending->base, pending->base.rect());
            packed = annot::writeProject(pending->doc, pending->base);
            if (packed.isEmpty())
                return Result{};
        }
        if (radius)
            image = roundedCorners(std::move(image), radius);
        return Result{image, packed};
    }, [=, this](Result result) {
        if (result.image.isNull()) {
            if (pending) {
                c.m_draft = Capture::Draft{*pending, origin};
                c.m_draftTimer.start();
            }
            if (c.m_callbacks.cannotShow)
                c.m_callbacks.cannotShow(tr("截图合成失败，请从草稿或历史恢复"));
            return;
        }
        if (pending && (action == Action::Ocr || action == Action::OcrTranslate || action == Action::OcrTable
            || action == Action::OcrCopy || action == Action::OcrSearch || action == Action::OcrWeb
            || action == Action::Qr || action == Action::Formula || action == Action::Hang || action == Action::Collage)) {
            c.m_draft = Capture::Draft{*pending, origin};
            c.m_draftTimer.start();
        }
        c.publish(action, result.image, result.project, origin, id, path, dpr, rect, file, read);
    });
}

void Capture::recover(const QImage& image, const QByteArray& project, QPoint origin)
{
    if (!project.isEmpty()) {
        if (auto parsed = annot::readProject(project, nullptr)) {
            m_draft = Draft{std::move(*parsed), origin};
            m_draftTimer.start();
        }
    }
    if (m_callbacks.pins) {
        if (auto* pins = m_callbacks.pins())
            if (auto* pin = pins->pin(image, origin, true, project))
                pin->note(tr("输出失败，已保留贴图。按 E 继续编辑或另存为。"));
    }
}

void WaylandOverlay::save(QImage image, QByteArray project, QPoint origin, const QString& path)
{
    saveImage(c.m_saver, this, image, path, [this, image, project, origin](const QString& name, const QString& error) {
        if (!error.isEmpty())
            c.recover(image, project, origin);
        if (c.m_callbacks.saved)
            c.m_callbacks.saved(name, error);
    }, c.m_callbacks.saveFolder ? c.m_callbacks.saveFolder() : QString(), {},
        c.m_callbacks.saveNameFormat ? c.m_callbacks.saveNameFormat() : QString(), c.m_sourceApp);
}

void WaylandOverlay::decode(const QImage& image, QRect where)
{
    dispatch(this, [image] { return readQrCodes(image); }, [this, where](QStringList codes) {
        if (c.m_callbacks.qr)
            c.m_callbacks.qr(codes, where);
    });
}


void WindowSnapshot::clear() { m_rects.clear(); m_entries.clear(); }
}
