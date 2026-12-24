#include "WaylandOverlay.h"
#include <QWidget>
#include <QScopedValueRollback>
#include <QQuickItem>
#include "Jobs.h"
#include "QrCode.h"
#include "CaptureOcr.h"
#include "RoundedCorners.h"
#include "DiagnosticLog.h"
#include <LayerShellQt/Window>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QMouseEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::capture {
using Layer = LayerShellQt::Window;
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
    auto bus = QDBusConnection::sessionBus();
    bus.connect(u"org.freedesktop.ScreenSaver"_s, u"/ScreenSaver"_s, u"org.freedesktop.ScreenSaver"_s,
        u"ActiveChanged"_s, this, SLOT(lockChanged(bool)));
    bus.connect(u"org.freedesktop.ScreenSaver"_s, u"/org/freedesktop/ScreenSaver"_s, u"org.freedesktop.ScreenSaver"_s,
        u"ActiveChanged"_s, this, SLOT(lockChanged(bool)));
    auto system = QDBusConnection::systemBus();
    system.connect(u"org.freedesktop.login1"_s, {}, u"org.freedesktop.login1.Session"_s, u"Lock"_s, this, SLOT(deactivate()));
    system.connect(u"org.freedesktop.login1"_s, {}, u"org.freedesktop.login1.Manager"_s,
        u"PrepareForSleep"_s, this, SLOT(deactivate()));
    auto message = QDBusMessage::createMethodCall(u"org.freedesktop.login1"_s, u"/org/freedesktop/login1"_s,
        u"org.freedesktop.login1.Manager"_s, u"GetSession"_s);
    message << qEnvironmentVariable("XDG_SESSION_ID");
    auto* query = new QDBusPendingCallWatcher(system.asyncCall(message), this);
    connect(query, &QDBusPendingCallWatcher::finished, this, [this, query, system]() mutable {
        QDBusPendingReply<QDBusObjectPath> reply = *query;
        query->deleteLater();
        if (!reply.isError())
            system.connect(u"org.freedesktop.login1"_s, reply.value().path(), u"org.freedesktop.DBus.Properties"_s,
                u"PropertiesChanged"_s, this, SLOT(sessionChanged(QString,QVariantMap,QStringList)));
    });
}

void WaylandOverlay::sessionChanged(QString interface, QVariantMap changes, QStringList invalid)
{
    if (interface == u"org.freedesktop.login1.Session" &&
        (!changes.value(u"Active"_s, true).toBool() || invalid.contains(u"Active"_s) || changes.value(u"LockedHint"_s).toBool()))
        abort();
}

void WaylandOverlay::lockChanged(bool on)
{
    locked = on;
    if (on)
        abort();
}

void WaylandOverlay::deactivate() { abort(); }

void Capture::cancelAll()
{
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
    if (locked || QGuiApplication::platformName() != u"wayland") {
        if (c.m_callbacks.cannotShow)
            c.m_callbacks.cannotShow(locked ? u"Session locked"_s : u"KWin Wayland required"_s);
        return false;
    }
    c.m_session.setOcrAvailable(CaptureOcr::available());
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

static void finishWarm(QQuickWindow* window)
{
    if (!window->property("warmingLayer").toBool()) return;
    window->setProperty("warmingLayer",false);
    window->hide();
    auto* layer = Layer::get(window);
    layer->setMargins({});
    layer->setAnchors(Layer::Anchors(Layer::AnchorLeft) | Layer::AnchorRight | Layer::AnchorTop | Layer::AnchorBottom);
    layer->setLayer(Layer::LayerOverlay);
    layer->setActivateOnShow(true);
}

void WaylandOverlay::prepare(QQuickWindow* w, QScreen* screen, CaptureScreen* model, bool warm)
{
    w->resize(screen->size());
    auto* layer = Layer::get(w);
    layer->setScreen(screen);
    layer->setScope(u"linuxshun-capture"_s);
    layer->setLayer(Layer::LayerOverlay);
    layer->setAnchors(Layer::Anchors(Layer::AnchorLeft) | Layer::AnchorRight | Layer::AnchorTop | Layer::AnchorBottom);
    layer->setExclusiveZone(-1);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    w->installEventFilter(this);
    if (auto* box = w->findChild<QQuickItem*>(u"captureSizeBox"_s))
        connect(box, SIGNAL(measuredChanged()), this, SLOT(refreshSize()));
    if (!warm) return;
    if (qApp->property("standaloneCapture").toBool()) {
        model->setGeometry(QRect({},screen->size()*screen->devicePixelRatio()),screen->devicePixelRatio(),screen->size());
        w->contentItem()->polish();
        if (w->grabWindow().isNull()) qInfo("Hidden overlay initialized without a rendered frame");
        return;
    }
    // 常驻插件预先走一次真实的交换链。只用合成纹理，背景层移出输出，不请求输入。
    model->setGeometry(QRect({}, screen->size()*screen->devicePixelRatio()),screen->devicePixelRatio(),screen->size());
    QImage stub(32,32,QImage::Format_ARGB32_Premultiplied);
    stub.fill(Qt::transparent);
    model->setImage(stub);
    w->setProperty("warmingLayer",true);
    layer->setActivateOnShow(false);
    layer->setLayer(Layer::LayerBackground);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    layer->setMargins(QMargins(0,-w->height()-4096,0,0));
    connect(w, &QQuickWindow::frameSwapped, w, [w,model] {
        if (!w->property("warmingLayer").toBool()) return;
        finishWarm(w);
        model->setImage({});
        if (qEnvironmentVariableIsSet("WINSHUN_NESTED")) qInfo("Capture overlay prepared");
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
    geometry(model, w);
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
            Layer::get(o.window)->setKeyboardInteractivity(o.model->index() == index ?
                Layer::KeyboardInteractivityExclusive : Layer::KeyboardInteractivityNone);
    }
}

void WaylandOverlay::withdraw()
{
    if (displayed)
        qInfo("Capture overlay withdrawn");
    displayed = false;
    waitingPointer = false;
    ++generation;
    watchdog.stop();
    focus(-1);
    for (auto& o : c.m_overlays) {
        if (o.window)
            o.window->hide();
        o.cloaked = false;
    }
    if (auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
        wl_display_flush(wayland->display());
}

void WaylandOverlay::check()
{
    if (!displayed)
        return;
    const bool valid = !locked && c.m_overlays.size() == outputs.size() &&
        std::ranges::all_of(c.m_overlays, [](const auto& o) {
            return o.screen && o.window && o.window->isVisible() && o.window->isExposed()
                && o.window->size() == o.screen->size() && qAbs(o.window->devicePixelRatio() - o.model->dpr()) < 0.02;
        });
    const bool focused = QGuiApplication::applicationState() == Qt::ApplicationActive
        && std::ranges::any_of(c.m_overlays, [](const auto& o) { return o.window && o.window->isActive(); });
    if (valid && focused && c.m_reported) {
        lost.invalidate();
        return;
    }
    if (!lost.isValid())
        lost.start();
    if (lost.elapsed() > (c.m_reported ? 450 : 1800)) {
        qWarning() << "Capture watchdog cancelled overlay" << valid << focused << c.m_reported;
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
    const double total = c.m_clock.nsecsElapsed() / 1e6;
    if (timings.size() >= 128)
        timings.removeFirst();
    timings.append({grabbed, built - grabbed, total - built, total});
    QJsonArray outputs;
    for (double ms : firstFrames)
        outputs.append(ms);
    const QJsonObject sample{{u"grab"_s, grabbed}, {u"build"_s, built - grabbed}, {u"first"_s, total - built},
        {u"total"_s, total}, {u"outputs"_s, outputs}};
    if (qEnvironmentVariableIsSet("WINSHUN_NESTED"))
        qInfo() << "Capture presented" << std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    qInfo().noquote() << "Capture latency" << QJsonDocument(sample).toJson(QJsonDocument::Compact);
}

void WaylandOverlay::unavailable(const char* name)
{
    unsupported(name);
    if (c.m_session.active())
        c.m_session.notify(tr("Linux 版暂未实现此功能"));
    else if (c.m_callbacks.cannotShow)
        c.m_callbacks.cannotShow(tr("Linux 版暂未实现此功能"));
}

bool WaylandOverlay::accept(Action action)
{
    if (action != Action::Record)
        return true;
    unavailable("recording / GIF");
    return false;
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
