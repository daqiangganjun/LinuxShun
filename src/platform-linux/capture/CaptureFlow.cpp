#include <QJsonArray>
#include "Platform.h"
#include "Protocol.h"
#include "WaylandOverlay.h"
#include "LayerImage.h"
#include "Jobs.h"
#include "NestedInput.h"
#include "HostTest.h"
#include "PictureWrite.h"
#include <sys/syscall.h>
#include <poll.h>
#include <unistd.h>
#include "WindowFrame.h"
#include <QDBusInterface>
#include <QDir>
#include "Clipboard.h"
#include <QApplication>
#include <QFileDialog>
#include <QLineEdit>
#include <QMenu>
#include <QJsonDocument>
#include <QProcess>
#include <QTimer>
#include <QRandomGenerator>
#include <QTest>

using namespace Qt::StringLiterals;
namespace ws::captureplugin {
using namespace capture;

class CaptureFlow : public QObject {
    Q_OBJECT
public:
    QDir screens;
private:
    NestedInput route;
    CaptureApp* capture = nullptr;
    QQuickWindow* overlay = nullptr;

    void record(const QString& stage)
    {
        QTest::qWait(200);
        QString why;
        std::vector<Output> frames;
        QVERIFY2(freeze(frames, false, why), qPrintable(why));
        for (const auto& o : frames)
            QVERIFY(o.image.save(screens.filePath(stage + u"-"_s + o.name + u".png"_s)));
    }
    void drag(QWindow* window, QPoint from, QPoint to)
    {
        QTest::mouseMove(window, from);
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, (from + to) / 2);
        QTest::mouseMove(window, to);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
    }
    void key(Qt::Key code, Qt::KeyboardModifiers mods = {})
    {
        QTest::keyClick(overlay, code, mods);
        QTest::qWait(30);
    }
    void start(int screen = 0)
    {
        capture->m_capture->trigger();
        QCOMPARE(capture->m_capture->m_overlays.size(), 2u);
        for (const auto& o : capture->m_capture->m_overlays) {
            QVERIFY(o.window);
            QTRY_VERIFY(o.window->isExposed());
            qInfo() << "Overlay" << o.window->screen()->name() << o.window->size() << o.window->devicePixelRatio()
                    << o.model->rect() << o.model->dpr();
        }
        overlay = capture->m_capture->m_overlays.at(screen).window;
        QTRY_VERIFY_WITH_TIMEOUT(capture->m_capture->m_reported, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(overlay->isActive(), 1500);
    }
    static QImage clipboardImage()
    {
        return QImage::fromData(readSelection().bytes);
    }
private slots:
    void initTestCase()
    {
        QVERIFY(route.bind());
        route.move(240, 200);
    }
    void layout()
    {
        std::vector<Output> layout {
            {{}, {}, {-1200, -160, 1200, 800}, {0, 0, 1800, 1200}, 1.5, {}},
            {{}, {}, {0, 0, 1280, 900}, {0, 0, 1280, 900}, 1, {}}
        };
        arrange(layout);
        QCOMPARE(layout[0].pixels.right(), -1);
        Output rotated{{}, u"portrait"_s, {-200, 0, 3, 5}, {}, 1, {}};
        QVariantMap meta{{u"type"_s, u"raw"_s}, {u"screen"_s, rotated.name}, {u"width"_s, 3}, {u"height"_s, 5},
            {u"scale"_s, 1}, {u"format"_s, int(QImage::Format_RGBA8888)}, {u"stride"_s, 24}};
        auto padded = rotated.allocateRaw(meta);
        QCOMPARE(padded.bytesPerLine(), 24);
        padded.fill(QColor(30, 95, 175, 128));
        QCOMPARE(padded.convertToFormat(QImage::Format_RGB32).pixelColor(2, 4), QColor(30, 95, 175));
        meta[u"format"_s] = int(QImage::Format_RGB888);
        QCOMPARE(rotated.allocateRaw(meta).format(), QImage::Format_RGB888);
        meta[u"stride"_s] = 8;
        QVERIFY(rotated.allocateRaw(meta).isNull());
        std::vector<Output> rows{
            {{}, {}, {0,0,1000,600}, {0,0,2000,1200}, 2, {}},
            {{}, {}, {0,600,1000,600}, {0,0,1000,600}, 1, {}},
            {{}, {}, {1000,600,1000,600}, {0,0,1000,600}, 1, {}}
        };
        arrange(rows);
        QCOMPARE(rows[2].pixels.x(), 1000);
        QCOMPARE(rows[2].pixels.y(), rows[1].pixels.y());
        QCOMPARE(layout[1].pixels.topLeft(), QPoint());
        QCOMPARE(layout[0].local({-1100, -150}), QPoint(150, 15));
        QCOMPARE(layout[0].fromLogical({-20, 15, 40, 10}), QRect(-30, 103, 30, 15));
        QCOMPARE(layout[1].fromLogical({-20, 15, 40, 10}), QRect(0, 15, 20, 10));
    }

    void flow()
    {
        Protocol channel({});
        QStringList qmlWarnings;
        const QDir data(qEnvironmentVariable("WORK") + u"/data"_s);
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        auto& ctrl = *app.m_capture;
        capture = &app;
        connect(&app.m_qml, &QQmlEngine::warnings, &app, [&](const QList<QQmlError>& list) {
            for (const auto& warning : list)
                qmlWarnings.append(warning.toString());
        });
        app.showSettings();
        QVERIFY(app.m_settingsWindow);
        QTRY_VERIFY(app.m_settingsWindow->isExposed());
        QTest::qWait(300);
        record(u"01-settings"_s);
        auto* options = app.m_settingsWindow->findChild<QQuickItem*>(u"captureOptions"_s);
        QVERIFY(options);
        for (int tab : {1, 2, 3, 4, 5, 6, 0}) {
            QVERIFY(options->setProperty("currentGroup", tab));
            QTest::qWait(45);
            QVERIFY(options->height() > 0);
        }
        QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.join(u'\n')));
        auto* guarded = app.m_settingsWindow->findChild<QQuickItem*>(u"captureGuardedKeysTabs"_s);
        QVERIFY(guarded && !guarded->isEnabled());
        app.m_settings.setCaptureControlsUia(false);
        QTRY_VERIFY(!ctrl.m_detectElements);
        app.m_settings.setCaptureControlsUia(true);
        QTRY_VERIFY(ctrl.m_detectElements);
        auto* toggle = app.m_settingsWindow->findChild<QQuickItem*>(u"captureKeyHintsSwitch"_s);
        QVERIFY(toggle && toggle->isVisible());
        auto* flick = app.m_settingsWindow->findChild<QQuickItem*>(u"captureSettingsFlick"_s);
        QVERIFY(flick);
        flick->setProperty("contentY", toggle->mapToScene({0, 0}).y() - 380);
        QTest::qWait(100);
        const bool hints = app.m_settings.options().keyHints;
        QTest::mouseClick(app.m_settingsWindow.data(), Qt::LeftButton, {}, toggle->mapToScene(toggle->boundingRect().center()).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(app.m_settings.options().keyHints, !hints, 1000);
        QCOMPARE(CaptureOptions::load(data.filePath(u"capture.ini"_s)).keyHints, !hints);
        app.m_settings.setCaptureSaveFolder(screens.path());
        QRect active;
        const auto rects = ctrl.platform->windows.snapshot(currentOutputs(), &active);
        qInfo() << "Managed windows" << rects.size() << active;
        QVERIFY(!active.isEmpty());
        start();
        QVERIFY(!QTest::currentTestFailed());
        QVERIFY(overlay);
        auto* firstOverlay = overlay;
        QTest::mouseMove(overlay, active.center());
        record(u"02-hover"_s);
        QVERIFY(!ctrl.m_session.hoverRect().isEmpty());
        key(Qt::Key_Tab);
        QCOMPARE(ctrl.m_session.hoverRect(), active);
        key(Qt::Key_Tab);
        QVERIFY(ctrl.m_overlays[0].model->magnifierShown());
        const auto base = ctrl.m_overlays[0].model->image();
        const auto second = ctrl.platform->outputs.at(1);
        QVERIFY(qAbs(second.scale - 1.5) < 0.01);
        QCOMPARE(ctrl.m_overlays[1].model->pixels(), QSize(1280, 900));
        const QRect desired(180, 145, 781, 421);
        drag(overlay, desired.topLeft(), desired.bottomRight());
        QTRY_COMPARE(ctrl.m_session.selectionRect(), QRect(180, 145, 781, 421));
        record(u"03-selection"_s);
        key(Qt::Key_Right);
        QCOMPARE(ctrl.m_session.selectionRect(), desired.translated(1, 0));
        key(Qt::Key_Left);
        key(Qt::Key_1);
        drag(overlay, {290, 260}, {490, 360});
        auto* model = ctrl.m_session.annotation();
        QCOMPARE(model->itemCount(), 1);
        key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(model->itemCount(), 0);
        key(Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(model->itemCount(), 1);
        key(Qt::Key_3);
        drag(overlay, {740, 405}, {530, 352});
        QCOMPARE(model->itemCount(), 2);
        record(u"04-annotations"_s);
        key(Qt::Key_C, Qt::ControlModifier);
        QTRY_VERIFY(!ctrl.m_session.active());
        QTRY_VERIFY_WITH_TIMEOUT(!clipboardImage().isNull(), 2000);
        const auto copied = clipboardImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(copied.size(), desired.size());
        QVERIFY(copied != base.copy(desired));
        QVERIFY(copied.save(screens.filePath(u"05-copied.png"_s)));
        record(u"05-clipboard"_s);
        ctrl.m_history.flush();
        start();
        QVERIFY(!QTest::currentTestFailed());
        key(Qt::Key_Comma);
        QCOMPARE(ctrl.m_historyAt, 0);
        QCOMPARE(model->itemCount(), 2);
        key(Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!ctrl.m_session.active());
        QTRY_COMPARE(pendingJobs.load(), 0);
        ctrl.m_history.flush();
        const auto files = screens.entryList({u"*.png"_s}, QDir::Files, QDir::Time);
        const QImage saved(screens.filePath(files.first()));
        QCOMPARE(saved.convertToFormat(QImage::Format_RGB32), copied);
        record(u"06-saved"_s);
        start();
        QVERIFY(!QTest::currentTestFailed());
        key(Qt::Key_Comma);
        bool accepted = false;
        QTimer::singleShot(300, &app, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            const auto path = data.absoluteFilePath(u"explicit.png"_s);
            dialog->setDirectory(data.absolutePath());
            auto* name = dialog->findChild<QLineEdit*>(u"fileNameEdit"_s);
            if (!name) { dialog->reject(); return; }
            name->selectAll();
            QTest::keyClicks(name, QFileInfo(path).fileName());
            accepted = QMetaObject::invokeMethod(dialog, "accept");
            if (dialog->isVisible())
                dialog->reject();
        });
        ctrl.m_session.act(int(CaptureSession::Action::SaveAs));
        QTRY_VERIFY_WITH_TIMEOUT(accepted, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.m_session.active(), 2000);
        QTRY_COMPARE(pendingJobs.load(), 0);
        ctrl.m_history.flush();
        const QImage as(data.absoluteFilePath(u"explicit.png"_s));
        QCOMPARE(as.convertToFormat(QImage::Format_RGB32), copied);
        QVERIFY(as.save(screens.filePath(u"06-save-as.png"_s)));
        start();
        QVERIFY(!QTest::currentTestFailed());
        key(Qt::Key_Comma);
        QCOMPARE(ctrl.m_historyAt, 0);
        QCOMPARE(model->itemCount(), 2);
        key(Qt::Key_F3);
        QTRY_VERIFY(app.m_pins && app.m_pins->count() == 1);
        PinWindow* pin = app.m_pins->all().front();
        QVERIFY(!pin->project().isEmpty());
        auto* surface = reinterpret_cast<QWindow*>(pin->hwnd());
        QTRY_VERIFY(surface->isExposed());
        record(u"07-pinned"_s);
        auto before = pin->pictureRect();
        drag(surface, {240, 180}, {310, 240});
        QCOMPARE(pin->pictureRect().topLeft(), before.topLeft() + QPoint(70, 60));
        QWheelEvent zoom({250, 180}, {}, {}, {0, -120}, Qt::NoButton, {}, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(surface, &zoom);
        QTRY_VERIFY(pin->zoom() < 1);
        QWheelEvent alpha({250, 180}, {}, {}, {0, -120}, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(surface, &alpha);
        QVERIFY(pin->opacity() < 1);
        record(u"08-moved"_s);
        QTest::keyClick(surface, Qt::Key_E);
        QTRY_VERIFY(app.m_editor && app.m_editor->isOpen());
        QCOMPARE(app.m_editor->model()->itemCount(), 2);
        record(u"09-reedit"_s);
        app.m_editor->model()->selectAll();
        QCOMPARE(app.m_editor->model()->selectedCount(), 2);
        QTest::keyClick(app.m_editWindow.data(), Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(app.m_editor->model()->modified());
        app.m_editor->act(int(CaptureSession::Action::Copy));
        QTRY_VERIFY(!app.m_editor->isOpen());
        const QImage edited = pin->image().convertToFormat(QImage::Format_RGB32);
        QVERIFY(edited != copied);
        QVERIFY(edited.save(screens.filePath(u"09-edited.png"_s)));
        QTRY_VERIFY(pin->visibleNow());
        const auto group = app.m_pins->createGroup(u"Review"_s, pin);
        QVERIFY(group);
        app.m_pins->switchGroup(group->id);
        QVERIFY(pin->visibleNow());
        QTest::keyClick(surface, Qt::Key_Escape);
        QTRY_COMPARE(app.m_pins->count(), 0);
        app.menuChosen(u"pinLast"_s);
        QTRY_COMPARE(app.m_pins->count(), 1);
        record(u"10-restored"_s);
        QCOMPARE(app.m_pins->all().front()->image().convertToFormat(QImage::Format_RGB32), edited);
        auto* restored = app.m_pins->all().front();
        auto* restoredWindow = reinterpret_cast<QWindow*>(restored->hwnd());
        QTimer::singleShot(220, &app, [this] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            for (auto* widget : QApplication::topLevelWidgets())
                if (!menu && widget->isVisible())
                    menu = qobject_cast<QMenu*>(widget);
            if (!menu)
                return;
            for (auto* action : menu->actions()) {
                if (action->text() == u"复制为文件") {
                    record(u"11-pin-menu"_s);
                    menu->setActiveAction(action);
                    QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(action).center());
                    if (menu->isVisible()) menu->close();
                    return;
                }
            }
            menu->close();
        });
        QTest::mouseClick(restoredWindow, Qt::RightButton, {}, {260, 180});
        QTRY_COMPARE_WITH_TIMEOUT(readSelection().mime, QByteArray("text/uri-list"), 3000);
        const auto selection = readSelection();
        QCOMPARE(selection.mime, QByteArray("text/uri-list"));
        const auto path = QUrl::fromEncoded(selection.bytes.trimmed()).toLocalFile();
        QCOMPARE(QImage(path).convertToFormat(QImage::Format_RGB32), edited);
        record(u"11-file"_s);
        app.menuChosen(u"pinLast"_s);
        QTRY_COMPARE(app.m_pins->count(), 2);
        QCOMPARE(app.m_pins->all().back()->image().convertToFormat(QImage::Format_RGB32), edited);
        app.m_pins->closeAll();
        QImage sample(240, 120, QImage::Format_RGB32);
        sample.fill(Qt::cyan);
        auto* crossPin = app.pins().pin(sample, {790, 440});
        QVERIFY(crossPin);
        auto* surfacePin = reinterpret_cast<QWindow*>(crossPin->hwnd());
        QTRY_VERIFY(surfacePin->isExposed());
        route.move(905, 510);
        route.button(true);
        route.move(1160, 395);
        route.move(1440, 260);
        route.button(false);
        QTRY_VERIFY_WITH_TIMEOUT(crossPin->pictureRect().x() > 1280, 1500);
        const auto finalPin = crossPin->pictureRect();
        route.move(1580, 230);
        QCOMPARE(crossPin->pictureRect(), finalPin);
        app.m_pins->closeAll();
        app.m_settingsWindow->hide();
        QTest::qWait(300);
        ctrl.triggerWhole(Capture::Whole::Screen, u"none"_s);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.m_session.selectionScreen(), 1, 1500);
        ctrl.cancelAll();
        start(1);
        QVERIFY(!QTest::currentTestFailed());
        auto* other = ctrl.m_overlays[1].window.data();
        QCOMPARE(ctrl.m_session.inputAt(1, 800.25, 23).second.x(), 1201);
        drag(other, {80, 120}, {380, 310});
        QCOMPARE(ctrl.m_session.selectionScreen(), 1);
        QCOMPARE(ctrl.m_session.selectionRect(), QRect(120, 180, 451, 286));
        record(u"12-fractional"_s);
        overlay = other;
        QTRY_VERIFY_WITH_TIMEOUT(other->isActive(), 2000);
        key(Qt::Key_F);
        QVERIFY(ctrl.m_session.sizeEditing());
        auto* box = other->findChild<QQuickItem*>(u"captureSizeBox"_s);
        QVERIFY(box);
        key(Qt::Key_3);
        key(Qt::Key_2);
        key(Qt::Key_0);
        QCOMPARE(box->property("typedWidth").toInt(), 320);
        key(Qt::Key_Tab);
        QCOMPARE(box->property("typedWidth").toInt(), 320);
        key(Qt::Key_2);
        key(Qt::Key_0);
        key(Qt::Key_0);
        key(Qt::Key_Return);
        QCOMPARE(ctrl.m_session.selectionRect().size(), QSize(320, 200));
        record(u"13-size"_s);
        ctrl.cancelAll();
        // 两屏图案的颜色和行列都不同，导出错屏或移动一个像素就会失败。
        std::vector<std::unique_ptr<LayerImage>> samples;
        for (const auto& out : currentOutputs()) {
            auto& surface = samples.emplace_back(std::make_unique<LayerImage>());
            surface->image = QImage(out.pixels.size(), QImage::Format_RGB32);
            for (int y = 0; y < surface->image.height(); ++y) {
                auto* row = reinterpret_cast<QRgb*>(surface->image.scanLine(y));
                for (int x = 0; x < surface->image.width(); ++x)
                    row[x] = qRgb(40 + (x % 128), 80 + (y % 160), samples.size() == 1 ? 30 : 220);
            }
            surface->place(out.pixels.topLeft(), true);
            surface->show();
            QTRY_VERIFY(surface->isExposed());
        }
        route.move(770, 350);
        QTest::qWait(250);
        start();
        QVERIFY(!QTest::currentTestFailed());
        drag(overlay, {1120, 200}, {1400, 300});
        QCOMPARE(ctrl.m_session.selectionScreen(), CaptureSession::kDesktop);
        QCOMPARE(ctrl.m_session.selectionRect(), QRect(1120, 200, 341, 251));
        auto* right = ctrl.m_overlays[1].model;
        QCOMPARE(right->cursor(), QPoint(180, 450));
        QVERIFY(right->cursorHere() && right->magnifierShown());
        QVERIFY(!ctrl.m_overlays[0].model->magnifierShown());
        QCOMPARE(right->color(), colorHex(right->image().pixel(180, 450)));
        record(u"14-spanning"_s);
        const auto leftPixels = ctrl.m_overlays[0].model->image().copy(1120, 200, 160, 251);
        const auto rightPixels = right->image().copy(0, 200, 181, 251);
        QVERIFY(leftPixels.pixelColor(159, 80).blue() < 80);
        QVERIFY(rightPixels.pixelColor(0, 80).blue() > 180);
        QVERIFY(leftPixels.pixel(158, 78) != leftPixels.pixel(159, 78));
        key(Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(clipboardImage().size(), QSize(341, 251));
        const auto exported = clipboardImage().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(exported.copy(0, 0, 160, 251), leftPixels);
        QCOMPARE(exported.copy(160, 0, 181, 251), rightPixels);
        QVERIFY(exported.save(screens.filePath(u"14-export.png"_s)));
        QCOMPARE(firstOverlay, overlay);
        start();
        QVERIFY(!QTest::currentTestFailed());
        route.move(200, 170);
        route.button(true);
        route.move(760, 430);
        route.button(false);
        QTRY_COMPARE_WITH_TIMEOUT(ctrl.m_session.selectionRect(), QRect(200, 170, 561, 261), 1200);
        route.key(KEY_1);
        route.move(255, 215);
        route.button(true);
        route.move(430, 295);
        route.button(false);
        QCOMPARE(ctrl.m_session.annotation()->itemCount(), 1);
        route.key(KEY_ENTER);
        QTRY_VERIFY(!ctrl.busy());
        QTRY_COMPARE(clipboardImage().size(), QSize(561, 261));
        const auto bmp = QImage::fromData(readSelection("image/bmp").bytes);
        QCOMPARE(bmp.convertToFormat(QImage::Format_RGB32), clipboardImage().convertToFormat(QImage::Format_RGB32));
        const auto pid = lastClipboardOwner();
        QVERIFY(pid > 0);
        const int owner = syscall(SYS_pidfd_open, pid, 0);
        QVERIFY(owner >= 0);
        QVERIFY(clipboardImage().save(screens.filePath(u"16-routed.png"_s)));
        samples.clear();
        app.m_settingsWindow->show();
        QTRY_VERIFY(app.m_settingsWindow->isExposed());
        QTest::qWait(350);
        route.move(410, 200);
        QProcess full;
        full.start(QCoreApplication::applicationDirPath() + u"/WinShunCapture"_s, {u"--fullscreen"_s});
        QTRY_COMPARE_WITH_TIMEOUT(full.state(), QProcess::NotRunning, 10000);
        QCOMPARE(full.exitCode(), 0);
        pollfd pfd{owner, POLLIN, 0};
        QCOMPARE(::poll(&pfd, 1, 2000), 1);
        ::close(owner);
        QVERIFY(QFileInfo::exists(path));
        QTRY_COMPARE(clipboardImage().size(), QSize(1280, 900));
        QVERIFY(clipboardImage().save(screens.filePath(u"15-after-exit.png"_s)));
        QVERIFY(clipboardImage().pixelColor(430, 200).lightness() > 64);
        QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.join(u'\n')));
    }

    void recovery()
    {
        route.move(400, 210);
        Protocol channel({});
        const QDir dir(qEnvironmentVariable("WORK") + u"/recovery"_s);
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), dir.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        auto& ctrl = *app.m_capture;
        ctrl.prewarm(std::chrono::milliseconds(0));
        QTRY_COMPARE(ctrl.m_overlays.size(), 2u);
        for (const auto& overlay : ctrl.m_overlays)
            QVERIFY(!overlay.window->isVisible());
        ctrl.startDelayed(3);
        QVERIFY(ctrl.counting());
        ctrl.trigger();
        QVERIFY(!ctrl.busy());
        ctrl.trigger();
        QTRY_VERIFY(ctrl.m_reported);
        ctrl.trigger();
        QVERIFY(!ctrl.busy());
        ctrl.triggerCopy();
        QCOMPARE(ctrl.m_session.quickMode(), CaptureSession::QuickMode::Copy);
        ctrl.triggerPin();
        QCOMPARE(ctrl.m_session.quickMode(), CaptureSession::QuickMode::Pin);
        ctrl.triggerPin();
        QVERIFY(!ctrl.busy());
        ctrl.trigger();
        QTRY_VERIFY(ctrl.m_reported);
        ctrl.platform->lockChanged(true);
        QVERIFY(!ctrl.busy());
        ctrl.platform->lockChanged(false);
        QObject::disconnect(ctrl.m_overlays.front().window, &QQuickWindow::frameSwapped, &ctrl, nullptr);
        ctrl.trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 3000);
        QVERIFY(!ctrl.m_reported);
        ctrl.destroyOverlays();
        ctrl.trigger();
        QTRY_VERIFY(ctrl.m_reported);
        ctrl.m_overlays.front().window->hide();
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 2000);
        start();
        QVERIFY(!QTest::currentTestFailed());
        drag(overlay, {125, 110}, {860, 490});
        key(Qt::Key_1);
        drag(overlay, {200, 160}, {400, 280});
        ctrl.triggerCopy();
        QTRY_COMPARE(pendingJobs.load(), 0);
        ctrl.m_history.flush();
        start();
        QVERIFY(!QTest::currentTestFailed());
        drag(overlay, {125, 110}, {860, 490});
        key(Qt::Key_1);
        drag(overlay, {200, 160}, {400, 280});
        key(Qt::Key_Comma);
        QCOMPARE(ctrl.m_historyAt, 0);
        key(Qt::Key_Period);
        QCOMPARE(ctrl.m_historyAt, -1);
        key(Qt::Key_3);
        drag(overlay, {600, 270}, {420, 225});
        QCOMPARE(ctrl.m_session.annotation()->itemCount(), 2);
        key(Qt::Key_Comma);
        key(Qt::Key_Period);
        QCOMPARE(ctrl.m_session.annotation()->itemCount(), 2);
        ctrl.m_session.act(int(CaptureSession::Action::Collage));
        QVERIFY(ctrl.m_session.active());
        QCOMPARE(ctrl.m_session.annotation()->itemCount(), 2);
        ctrl.trigger();
        QVERIFY(ctrl.hasDraft());
        QVERIFY(!ctrl.busy());
        ctrl.restoreDraft();
        QVERIFY(!ctrl.hasDraft());
        QVERIFY(app.m_pins && app.m_pins->count());
        app.m_pins->closeAll();
        QFile blocked(dir.filePath(u"plain-file"_s));
        QVERIFY(blocked.open(QIODevice::WriteOnly));
        blocked.close();
        app.m_settings.setCaptureSaveFolder(blocked.fileName());
        QTest::qWait(80);
        route.move(330, 180);
        ctrl.triggerWhole(Capture::Whole::Screen, u"save"_s);
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 2000);
        QTRY_COMPARE(app.m_pins->count(), 1);
        for (const auto& o : ctrl.m_overlays)
            QVERIFY(!o.window->isVisible());
        app.m_pins->closeAll();
        start();
        QVERIFY(!QTest::currentTestFailed());
        route.key(KEY_ESC);
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 1500);

        QImage original(320, 200, QImage::Format_RGB32);
        original.fill(Qt::darkCyan);
        const auto path = dir.filePath(u"host.png"_s);
        QVERIFY(original.save(path));
        app.requested(81, u"picture"_s, {{u"action"_s, u"edit"_s}, {u"clipId"_s, 76}, {u"file"_s, path}});
        QVERIFY(app.m_editor && app.m_editor->isOpen());
        auto* model = app.m_editor->model();
        model->setTool(0);
        QTest::qWait(100);
        QVERIFY(model->pressFirst({40, 25}, {}) || model->pressSecond({40, 25}, {}));
        model->move({200, 130}, {});
        model->release({200, 130});
        QCOMPARE(model->itemCount(), 1);
        app.m_editor->act(int(CaptureSession::Action::Collage));
        QVERIFY(app.m_editor->isOpen());
        QVERIFY(app.m_editor->keyPressed(Qt::Key_S, Qt::ControlModifier));
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(app.m_editor->isOpen());
        QCOMPARE(model->itemCount(), 1);
        QVERIFY(model->canUndo());
        QCOMPARE(QImage(path).convertToFormat(QImage::Format_RGB32), original);
        const auto target = dir.filePath(u"saved"_s);
        app.m_settings.setCaptureSaveFolder(target);
        QTest::qWait(80);
        app.m_editor->keyPressed(Qt::Key_S, Qt::ControlModifier);
        QTRY_VERIFY(!app.m_editor->isOpen());
        QCOMPARE(QImage(path).convertToFormat(QImage::Format_RGB32), original);
        QCOMPARE(QDir(target).entryList({u"*.png"_s}, QDir::Files).size(), 1);
        QTRY_COMPARE(pendingJobs.load(), 0);
    }

    void hostAndLatency()
    {
        TestHost host;
        QVERIFY(host.start(qEnvironmentVariable("WORK") + u"/host"_s));
        for (int i = 0; i <= 20; ++i) {
            host.trigger();
            QVERIFY2(host.wait([&] { return host.timings.size() > i; }), "Hotkey did not produce both first frames");
            QTest::qWait(60);
            host.trigger();
            QVERIFY(host.wait([&] { return host.hidden > i; }));
        }
        QFile log(screens.absoluteFilePath(u"../latency.json"_s));
        QVERIFY(log.open(QIODevice::WriteOnly));
        QJsonArray samples;
        for (const auto& value : host.timings) {
            QCOMPARE(value.value(u"outputs"_s).toArray().size(), 2);
            samples.append(value);
        }
        log.write(QJsonDocument(samples).toJson());
        log.close();
        for (const auto& name : {u"grab"_s, u"build"_s, u"first"_s, u"total"_s, u"0"_s, u"1"_s}) {
            QList<double> ms;
            for (const auto& value : host.timings)
                ms.append(name.size() == 1 ? value.value(u"outputs"_s).toArray().at(name.toInt()).toDouble()
                                             : value.value(name).toDouble());
            const double cold = ms.takeFirst();
            std::ranges::sort(ms);
            qInfo().noquote() << "Latency" << name << "cold" << cold << "p50" << ms.at(9) << "p95" << ms.at(18);
        }
        host.trigger();
        QVERIFY(host.wait([&] { return host.timings.size() == 22; }));
        route.move(170, 150);
        route.button(true);
        route.move(700, 470);
        route.button(false);
        route.key(KEY_1);
        route.move(230, 210);
        route.button(true);
        route.move(540, 320);
        route.button(false);
        route.key(KEY_ENTER);
        QVERIFY(host.wait([&] { return !host.tools.empty(); }));
        const auto image = host.tools.last();
        QVERIFY(image.value(u"screenshot"_s).toBool());
        QVERIFY(image.value(u"copy"_s).toBool());
        QVERIFY(!image.value(u"origin"_s).toString().isEmpty());
        QVERIFY(QFileInfo(image.value(u"project"_s).toString()).size() > 0);
        QFile raw(image.value(u"file"_s).toString());
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QCOMPARE(raw.read(4), QByteArray("WIMG"));
        host.send({{u"method"_s, u"shutdown"_s}, {u"id"_s, 77}});
        QVERIFY(host.process.waitForFinished(3500));
        host.drain();
        QCOMPARE(host.process.exitCode(), 0);
        QVERIFY(host.releases > 0);
    }

    void singleInstance()
    {
        const auto program = QCoreApplication::applicationDirPath() + u"/WinShunCapture"_s;
        const auto root = qEnvironmentVariable("WORK") + u"/commands"_s;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"WS_DATA_DIR"_s, root);
        QProcess first;
        first.setProcessEnvironment(env);
        first.start(program, {u"--settings"_s});
        QVERIFY(first.waitForStarted());
        QTRY_VERIFY(QFile::exists(root + u"/.capture.lock"_s));
        auto submit = [&](QStringList args) {
            QProcess next;
            next.setProcessEnvironment(env);
            next.start(program, args);
            const bool ok = next.waitForFinished(4000) && next.exitCode() == 0;
            if (!ok) qWarning() << next.readAllStandardError();
            return ok;
        };
        QVERIFY(submit({u"--capture"_s}));
        QByteArray log;
        QTRY_VERIFY2_WITH_TIMEOUT((log += first.readAllStandardError()).contains("Capture latency"), log.constData(), 4200);
        QVERIFY(submit({u"--capture"_s}));
        QTRY_VERIFY_WITH_TIMEOUT((log += first.readAllStandardError()).contains("overlay withdrawn"), 2000);
        QVERIFY(submit({u"--show-pins"_s}));
        QVERIFY(submit({u"--quit"_s}));
        QTRY_COMPARE(first.state(), QProcess::NotRunning);
        QCOMPARE(first.exitCode(), 0);
    }

    void topology()
    {
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), qEnvironmentVariable("WORK") + u"/topology"_s);
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        auto& ctrl = *app.m_capture;
        start();
        QVERIFY(!QTest::currentTestFailed());
        QCOMPARE(QProcess::execute(u"kscreen-doctor"_s, {u"output.Virtual-1.disable"_s}), 0);
        QTRY_COMPARE(QGuiApplication::screens().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 1800);
        ctrl.trigger();
        QTRY_VERIFY(ctrl.m_reported);
        QCOMPARE(QProcess::execute(u"kscreen-doctor"_s, {u"output.Virtual-1.enable"_s}), 0);
        QTRY_COMPARE(QGuiApplication::screens().size(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!ctrl.busy(), 1800);
    }

    void slowClipboard()
    {
        QImage source(900, 850, QImage::Format_RGB32);
        QRandomGenerator samples(701);
        for (int y = 0; y < source.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(source.scanLine(y));
            for (int x = 0; x < source.width(); ++x)
                row[x] = samples.generate() | 0xff000000u;
        }
        QVERIFY(copyImage(source));
        const int owner = syscall(SYS_pidfd_open, lastClipboardOwner(), 0);
        QVERIFY(owner >= 0);
        QElapsedTimer clock;
        clock.start();
        bool replaced = false;
        auto data = readSelection("image/png", [&](qsizetype) {
            if (!replaced)
                replaced = copyText(u"next"_s);
            if (clock.elapsed() < 5400)
                QThread::msleep(180);
        });
        QVERIFY(replaced);
        QVERIFY(clock.elapsed() >= 5000);
        QCOMPARE(QImage::fromData(data.bytes).convertToFormat(QImage::Format_RGB32), source);
        pollfd pfd{owner, POLLIN, 0};
        QCOMPARE(::poll(&pfd, 1, 2000), 1);
        ::close(owner);
    }

    void storage()
    {
        const QDir root(qEnvironmentVariable("WORK") + u"/storage"_s);
        const auto folder = root.filePath(u"history"_s);
        QImage plain(32, 24, QImage::Format_RGB32);
        plain.fill(Qt::red);
        HistoryShot frame;
        frame.id = u"123"_s;
        frame.screen = 0;
        frame.selection = plain.rect();
        frame.screens = {{plain.rect(), 1, plain}};
        CaptureHistory history;
        history.setFolder(folder);
        history.add(frame);
        history.flush();
        QVERIFY(CaptureHistory::read(folder, frame.id));
        frame.id = u"456"_s;
        QVERIFY(QDir(folder).mkdir(u"456.part"_s));
        history.add(frame, u"123"_s);
        history.flush();
        QVERIFY(CaptureHistory::read(folder, u"123"_s));
        const auto link = root.filePath(u"link"_s);
        QVERIFY(QFile::link(folder, link));
        CaptureHistory linked;
        linked.setFolder(link);
        linked.setLimit(0);
        linked.flush();
        QVERIFY(CaptureHistory::read(folder, u"123"_s));
        QVERIFY(QFile::remove(link));
        const auto odd = root.filePath(u"odd.webp"_s);
        QVERIFY(!writeImageFile(plain, odd).isEmpty());
        QVERIFY(!QFileInfo::exists(odd));
        const auto fakePng = root.filePath(u"wrong.png"_s);
        QVERIFY(plain.save(fakePng, "JPG"));
        QVERIFY(!isWritableSourceFile(fakePng, folder));

        std::jthread unused;
        QStringList written;
        for (int i = 0; i < 3; ++i)
            saveImage(unused, this, plain, {}, [&](const QString& name, const QString& error) {
                QVERIFY2(error.isEmpty(), qPrintable(error));
                written.append(name);
            }, root.path(), {}, u"fixed-name"_s);
        QTRY_COMPARE(written.size(), 3);
        QCOMPARE(written.removeDuplicates(), 0);
        for (const auto& file : written)
            QCOMPARE(QImage(file).size(), plain.size());
    }

    void plugin()
    {
        QProcess plugin;
        plugin.start(QCoreApplication::applicationDirPath() + u"/WinShunCapture"_s, {u"--plugin"_s});
        QVERIFY(plugin.waitForStarted());
        plugin.write(R"({"id":1,"method":"initialize","params":{"capabilities":{"hostHotkeys":true}}}
{"id":2,"method":"query","params":{"text":"pin"}}
{"id":3,"method":"trayMenu"}
{"id":4,"method":"showSettings"}
{"id":5,"method":"picture","params":{"action":"pinText","text":"Layer pin"}}
{"method":"menu","params":{"id":"record"}}
{"id":6,"method":"shutdown"}
)");
        plugin.closeWriteChannel();
        QVERIFY(plugin.waitForFinished(5000));
        QCOMPARE(plugin.exitCode(), 0);
        QHash<int, QJsonObject> responses;
        for (const auto& line : plugin.readAllStandardOutput().trimmed().split('\n')) {
            const auto object = QJsonDocument::fromJson(line).object();
            QCOMPARE(object.value(u"jsonrpc"_s).toString(), u"2.0"_s);
            QVERIFY(!object.contains(u"error"_s));
            if (object.value(u"id"_s).isDouble())
                responses.insert(object.value(u"id"_s).toInt(), object.value(u"result"_s).toObject());
        }
        QCOMPARE(responses.size(), 6);
        QCOMPARE(responses[1].value(u"name"_s).toString(), u"winshun.capture"_s);
        QVERIFY(!responses[2].value(u"items"_s).toArray().isEmpty());
        QVERIFY(!responses[3].value(u"items"_s).toArray().isEmpty());
        QVERIFY(responses[5].value(u"pinned"_s).toBool());


    }
};
}

int main(int argc, char** argv)
{
    if (!ws::captureplugin::NestedInput::isolated())
        return 2;
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationDisplayName(u"Win顺"_s);
    app.setDesktopFileName(u"org.linuxshun.capture.flow"_s);
    if (app.arguments().value(1) == u"--clipboard-owner")
        return ws::capture::serveClipboard(app.arguments().value(2));
    app.setProperty("standaloneCapture", true);
    ws::captureplugin::registerCaptureTypes();
    ws::captureplugin::CaptureFlow flow;
    flow.screens = app.arguments().at(1);
    return QTest::qExec(&flow, 1, argv);
}
#include "CaptureFlow.moc"
