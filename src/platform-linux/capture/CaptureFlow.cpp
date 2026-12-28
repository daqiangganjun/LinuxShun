#include <QJsonArray>
#include <QTcpServer>
#include <QTcpSocket>
#include <BitMatrix.h>
#include <qrcode/QRWriter.h>
#include "SamplePage.h"
#include "TestPortal.h"
#include "Panels.h"
#include "platform/OcrPackage.h"
#include "Platform.h"
#include "CaptureOcr.h"
#include "CaptureFormula.h"
#include "RecordingWorker.h"
#include "PresenterHost.h"
#include "MediaCheck.h"
#include "RecordingInput.h"
#include <sys/resource.h>
#include <csignal>
#include "MotionPage.h"
#include "FormulaPicture.h"
#include "CaptureCollage.h"
#include "LineHost.h"
#include "platform/OcrFiles.h"
#include "Protocol.h"
#include "ScrollStitcher.h"
#include "FileClip.h"
#include "ModelArchive.h"
#include <QDesktopServices>
#include <QCryptographicHash>
#include <QDBusReply>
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
#include <KGlobalAccel>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QLineEdit>
#include <QMenu>
#include <QJsonDocument>
#include <QProcess>
#include <QTimer>
#include <QRandomGenerator>
#include <QTest>
#include <QSignalSpy>

using namespace Qt::StringLiterals;
namespace ws::captureplugin {
#include "captureQr.inc"
using namespace capture;

class CaptureFlow : public QObject {
    Q_OBJECT
public:
    QDir screens;
private:
    QUrl opened;
    Q_INVOKABLE void acceptedUrl(const QUrl& url) { opened = url; }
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
    void click(QQuickWindow* window, const QString& name)
    {
        auto* item = window->findChild<QQuickItem*>(name);
        QVERIFY(item && item->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
    }
    static QImage sample()
    {
        QImage image(610, 150, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        QFont font;
        font.setPixelSize(38);
        painter.setFont(font);
        painter.drawText(26, 55, u"Screen capture 2026"_s);
        painter.drawText(26, 115, u"截图识别与表格测试"_s);
        return image;
    }
    static QImage equation()
    {
        return FormulaPicture(u"x^2+y^2=z^2"_s, 36, Qt::black).image(2, 12, Qt::white);
    }
    static QImage clipboardImage()
    {
        return QImage::fromData(readSelection().bytes);
    }
private slots:
    void mediaRecording();
    void mediaPresenter();
    void mediaGif();
    void mediaPerformance();
    void mediaWindow();
    void mediaCrash();
    void realPixels();
    void selectedTranslation();
    void qrLink();
    void scriptCleanup();
    void downloadCancellation();
    void ownedCopies();
    void lineCommit();
    void lineLink();
    void preserveEdit();
    void diskReservation();
    void localOnly();
    void walletMissing();
    void cancelPin();
    void runtimeIntegrity();
    void readerChange();
    void lineResident();
    void clipboardFailure();
    void downloadRetry();
    void hoverReset();
    void scrollReview_data();
    void scrollReview();
    void initTestCase()
    {
        QVERIFY(route.bind());
        route.move(240, 200);
    }
    void dictionaries()
    {
        if (!qEnvironmentVariableIsSet("MODEL_TEST"))
            QSKIP("Explicit language installation test only");
        const QDir data(qEnvironmentVariable("WORK") + u"/dictionaries"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        app.showSettings();
        QTRY_VERIFY(app.m_settingsWindow && app.m_settingsWindow->isExposed());
        auto* window = app.m_settingsWindow.data();
        QTRY_VERIFY(window->findChild<QQuickItem*>(u"ocrLanguagePicker"_s));
        auto* picker = window->findChild<QQuickItem*>(u"ocrLanguagePicker"_s);
        auto* row = app.readerPackage()->preciseModel();
        auto* flick = window->findChild<QQuickItem*>(u"captureSettingsFlick"_s);
        QVERIFY(flick && picker->isEnabled());
        QTest::qWait(300);
        flick->setProperty("contentY", picker->mapToScene({0,0}).y() - 320);
        QTest::qWait(100);
        picker->forceActiveFocus();
        const QDir files(screens.absoluteFilePath(u"../ocr-languages"_s));
        QVERIFY(files.mkpath(u"."_s));
        for (const auto& item : ocr::languages()) {
            const QString file = files.filePath(ocr::fileName(item.model));
            QTest::keyClick(window, Qt::Key_Down);
            QTRY_VERIFY_WITH_TIMEOUT(row->working() || row->language() == item.id, 1500);
            QTRY_VERIFY_WITH_TIMEOUT(!row->working(), 30000);
            QVERIFY2(row->language() == item.id, qPrintable(row->languageStatus()));
            if (!QFileInfo::exists(file))
                QVERIFY(QFile::copy(ocr::ownModel().file, file));
            picker->forceActiveFocus();
        }
        record(u"41-dictionaries"_s);
    }
    void languages()
    {
        if (!qEnvironmentVariableIsSet("MODEL_TEST"))
            QSKIP("Explicit language installation test only");
        const QString root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
        qputenv("WS_COMPONENTS_DIR", root.toUtf8());
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), qEnvironmentVariable("WORK") + u"/language"_s);
        app.standalone = true;
        app.start({}, false);
        QVERIFY(CaptureOcr::available());
        app.showCaptureOcr(sample(), 1, {140, 100, 610, 150});
        QTRY_VERIFY(!app.captureOcr().busy());
        QTRY_VERIFY(app.m_ocrWindow->isExposed());
        click(app.m_ocrWindow, u"ocrLanguage"_s);
        QTRY_VERIFY(app.m_settingsWindow && app.m_settingsWindow->isExposed());
        QTest::qWait(400);
        auto* picker = app.m_settingsWindow->findChild<QQuickItem*>(u"ocrLanguagePicker"_s);
        QVERIFY(picker && picker->isVisible());
        QVERIFY(app.m_settingsWindow->contentItem()->contains(picker->mapToScene(picker->boundingRect().center())));
        record(u"40-language"_s);
        if (ocr::preciseModel().isEmpty()) {
            click(app.m_settingsWindow, u"preciseOcrButton"_s);
            QTRY_VERIFY_WITH_TIMEOUT(!ocr::preciseModel().isEmpty(), 45000);
        }
        app.m_settingsWindow->hide();
        app.closeCaptureOcr();
    }

    void automatic()
    {
        const QDir data(qEnvironmentVariable("WORK") + u"/automatic"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        route.move(470, 310);
        QProcess child;
        child.setProcessChannelMode(QProcess::ForwardedChannels);
        child.start(QCoreApplication::applicationFilePath(), {u"--test-portal"_s});
        QVERIFY(child.waitForStarted());
        const auto stop = qScopeGuard([&] { child.terminate(); child.waitForFinished(2000); });
        QTest::qWait(600);
        auto& ctrl = *app.m_capture;
        ctrl.triggerLong();
        QTRY_VERIFY(ctrl.m_reported);
        route.move(135, 130);
        route.button(true);
        route.move(415, 365);
        route.move(784, 609);
        route.button(false);
        QTRY_VERIFY(ctrl.m_long && ctrl.m_long->hasPreview());
        auto& run = *ctrl.m_long;
        run.setAutoScroll(true);
        QTRY_VERIFY_WITH_TIMEOUT(run.autoScroll(), 3000);
        route.move(391, 320);
        QTRY_VERIFY_WITH_TIMEOUT(run.pictureHeight() > 480, 4500);
        route.move(50, 790);
        QTest::qWait(500);
        const int height = run.pictureHeight();
        QDBusInterface portal(u"org.linuxshun.TestPortal"_s, u"/org/freedesktop/portal/desktop"_s, u"org.freedesktop.portal.RemoteDesktop"_s);
        const int calls = portal.call(u"count"_s).arguments().value(0).toInt();
        QVERIFY(calls > 0);
        QVERIFY(run.hint().contains(u"暂停"));
        record(u"39-automatic"_s);
        QCOMPARE(portal.call(u"count"_s).arguments().value(0).toInt(), calls);
        QCOMPARE(run.pictureHeight(), height);
        route.move(391, 320);
        const auto position = [] {
            QFile file(qEnvironmentVariable("WORK") + u"/scroll-position"_s);
            return file.open(QIODevice::ReadOnly) ? file.readAll().toInt() : -1;
        };
        QTRY_COMPARE_WITH_TIMEOUT(position(), 1300, 9000);
        QTRY_VERIFY2_WITH_TIMEOUT(!run.running(), qPrintable(run.diagnostics()), 5000);
        QTRY_VERIFY(app.m_editor && app.m_editor->isOpen());
        QVERIFY(ctrl.platform->longFallback.first.isNull());
        QVERIFY(!ctrl.hasDraft());
    }

    void hostedTranslation()
    {
        const auto root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
        if (!QFileInfo::exists(root + u"/"_s + QString(ocr::kVersion) + u"/.ready"_s))
            QSKIP("Use test.sh models to prepare the components");
        qputenv("WS_COMPONENTS_DIR", root.toUtf8());
        const auto clear = qScopeGuard([] { qunsetenv("WS_COMPONENTS_DIR"); });
        LayerImage picture;
        picture.image = sample();
        picture.place({140, 160}, true);
        picture.show();
        QTRY_VERIFY(picture.isExposed());
        TestHost host;
        QTcpServer local;
        QVERIFY(local.listen(QHostAddress::LocalHost));
        QProcess translator;
        translator.start(qApp->applicationDirPath()+u"/../lib/linuxshun/plugins/linuxshun.translate/LinuxShunTranslate"_s,QStringList{});
        QVERIFY(translator.waitForStarted());
        const auto stop=qScopeGuard([&]{translator.closeWriteChannel(); translator.waitForFinished(2000);});
        int ticket=0;
        auto call=[&](const QString& method,const QJsonObject& args) {
            const int id=++ticket;
            const QJsonObject message{{u"id"_s,id},{u"method"_s,method},{u"params"_s,args}};
            translator.write(QJsonDocument(message).toJson(QJsonDocument::Compact)+'\n');
            QJsonObject result;
            const auto answered=QTest::qWaitFor([&] {
                while (translator.canReadLine()) {
                    const auto response=QJsonDocument::fromJson(translator.readLine()).object();
                    if (response.value(u"id"_s).toInt()==id) {
                        result=response.value(u"result"_s).toObject();
                        return true;
                    }
                }
                return false;
            },3000);
            return answered ? result : QJsonObject{};
        };
        int requests=0;
        connect(&local,&QTcpServer::newConnection,&local,[&]{
            auto* socket=local.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                if (!socket->peek(socket->bytesAvailable()).contains("2026")) return;
                const auto data=socket->readAll();
                QVERIFY(data.startsWith("POST /v1/chat/completions"));
                ++requests;
                const QByteArray body=R"({"choices":[{"message":{"content":"宿主翻译"}}]})";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "+
                    QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
                socket->disconnectFromHost();
            });
        });
        QJsonObject settings{{u"provider"_s,u"openai"_s},{u"model"_s,u"fixture"_s},
            {u"endpoint"_s,u"http://127.0.0.1:%1/v1"_s.arg(local.serverPort())}};
        const auto ready=call(u"initialize"_s,{{u"settings"_s,settings},{u"locale"_s,u"zh"_s},{u"dataDir"_s,qEnvironmentVariable("WORK") + u"/translate"_s}});
        QVERIFY(ready.contains(u"protocolVersion"_s));
        host.translator=[&](const QString& text) {
            const auto rows=call(u"query"_s,{{u"command"_s,u"tr"_s},{u"source"_s,u"command"_s},
                {u"queryId"_s,ticket},{u"text"_s,text}}).value(u"items"_s).toArray();
            if (rows.isEmpty()) return QString();
            const auto item=rows.first().toObject();
            return item.value(u"id"_s)==u"t"_s ? item.value(u"copy"_s).toString(item.value(u"title"_s).toString()) : QString();
        };
        QVERIFY(host.start(qEnvironmentVariable("WORK") + u"/translation-host"_s));
        host.send({{u"method"_s, u"menu"_s}, {u"params"_s, QJsonObject{{u"id"_s, u"translate"_s}}}});
        QVERIFY(host.wait([&] { return !host.timings.isEmpty(); }));
        route.move(140, 160);
        route.button(true);
        route.move(400, 212);
        route.move(749, 309);
        route.button(false);
        QVERIFY(host.wait([&] { return host.translations > 0; }, 8000));
        for (int i = 0; i < 20; ++i) {
            host.drain();
            QTest::qWait(25);
        }
        QVERIFY(requests>0);
        QVERIFY(!host.requests.contains(QString()));
        QCOMPARE(QSet<QString>(host.requests.begin(),host.requests.end()).size(),host.requests.size());
        record(u"30-host-translation"_s);
        QImage translated = QImage(screens.filePath(u"30-host-translation-Virtual-0.png"_s)).copy(140,160,610,150);
        ocr::setComponentsRoot(root);
        CaptureOcr reader;
        reader.read(translated,1);
        QTRY_VERIFY_WITH_TIMEOUT(!reader.busy(),8000);
        QVERIFY(reader.text().contains(u"宿主翻译"));
        QVERIFY(!reader.text().contains(u"2026"));
    }

    void memory()
    {
        const auto root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
        if (!QFileInfo::exists(root + u"/formula-mfr-1.5/.ready"_s))
            QSKIP("Use test.sh models to prepare the components");
        qputenv("WS_COMPONENTS_DIR", root.toUtf8());
        const auto clear = qScopeGuard([] { qunsetenv("WS_COMPONENTS_DIR"); });
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), qEnvironmentVariable("WORK") + u"/memory"_s);
        app.standalone = true;
        app.start({}, false);
        QTest::qWait(400);
        const auto rss = [] {
            QFile status(u"/proc/self/status"_s);
            if (status.open(QIODevice::ReadOnly))
                for (auto line : status.readAll().split('\n'))
                    if (line.startsWith("VmRSS:"))
                        return line.simplified().split(' ').at(1).toInt();
            return 0;
        };
        QFile maps(u"/proc/self/maps"_s);
        QVERIFY(maps.open(QIODevice::ReadOnly));
        QVERIFY(!maps.readAll().contains("libonnxruntime"));
        const int idle = rss();
        QVERIFY(idle > 0);
        QTimer timer;
        int peak = idle;
        connect(&timer, &QTimer::timeout, &app, [&] { peak = std::max(peak, rss()); });
        timer.start(100);
        auto& text = app.captureOcr();
        auto& formula = app.captureFormula();
        QSignalSpy ocrIdle(&text, &CaptureOcr::modelUnloaded);
        QSignalSpy formulaIdle(&formula, &CaptureFormula::modelUnloaded);
        text.read(sample(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!text.busy() && !text.text().isEmpty(), 10000);
        const int ocrRss = rss();
        formula.read(equation());
        QTRY_VERIFY_WITH_TIMEOUT(!formula.busy() && !formula.latex().isEmpty(), 15000);
        const int combined = rss();
        qInfo() << "Reader loaded" << ocrRss << combined;
        QVERIFY(combined > idle);
        QElapsedTimer unloading;
        unloading.start();
        text.releasePicture();
        formula.discard();
        QTRY_VERIFY_WITH_TIMEOUT(!ocrIdle.isEmpty() && !formulaIdle.isEmpty(), 35000);
        QVERIFY(unloading.elapsed() >= 29000);
        QTest::qWait(300);
        QJsonObject report{{u"idle_kib"_s, idle}, {u"ocr_kib"_s, ocrRss}, {u"combined_kib"_s, combined},
            {u"peak_kib"_s, peak}, {u"unloaded_kib"_s, rss()}};
        qInfo() << "Reader RSS" << report;
        QFile file(screens.absoluteFilePath(u"../memory.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(report).toJson());
    }

    void scrolling()
    {
        const QDir data(qEnvironmentVariable("WORK") + u"/scroll"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        const auto page = SamplePage::make();
        const QString input = data.filePath(u"page.png"_s);
        QVERIFY(page.save(input));
        QProcess source;
        source.start(QCoreApplication::applicationFilePath(), {u"--page"_s, input});
        QVERIFY(source.waitForStarted());
        const auto stop = qScopeGuard([&] { source.terminate(); source.waitForFinished(2000); });
        route.move(370, 300);
        QTest::qWait(400);
        auto& ctrl = *app.m_capture;
        ctrl.triggerLong();
        QTRY_VERIFY(ctrl.m_reported);
        auto* w = ctrl.m_overlays.front().window.data();
        QVERIFY(w);
        route.move(135, 130);
        route.button(true);
        route.move(560, 418);
        route.move(784, 609);
        record(u"31-scroll-select"_s);
        route.button(false);
        QTRY_VERIFY(ctrl.m_long && ctrl.m_long->running());
        auto& run = *ctrl.m_long;
        QTRY_VERIFY_WITH_TIMEOUT(run.hasPreview(), 5000);
        QCOMPARE(run.pictureHeight(), 480);
        run.setAutoScroll(true);
        QTRY_VERIFY(!run.autoScroll() && run.hint().contains(u"手动"));
        record(u"32-manual"_s);
        route.move(391, 320);
        for (int i = 1; i <= 5; ++i) {
            route.wheel(15);
            QTRY_COMPARE_WITH_TIMEOUT(run.pictureHeight(), 480 + i * 145, 2800);
        }
        record(u"33-scrolled"_s);
        run.exportTo(LongCapture::Output::Copy);
        QTRY_VERIFY(!run.running() && !pendingJobs);
        const QImage result = clipboardImage().convertToFormat(QImage::Format_RGB32);
        QVERIFY(result.save(screens.filePath(u"34-scroll-result.png"_s)));
        QCOMPARE(result.size(), QSize(650, 1205));
        QCOMPARE(result, page.copy(15, 20, 650, 1205));
        QVERIFY(ctrl.platform->longFallback.first.isNull());
    }

    // 两块屏按真机布局（media-session.sh）：流里的画面与单帧截图逐像素相同，且不含自己的窗口和指针。
    void scrollStream()
    {
        const QString input = qEnvironmentVariable("WORK") + u"/stream-page.png"_s;
        QVERIFY(SamplePage::make().save(input));
        const auto nodes = [] {
            QProcess list;
            list.start(u"pw-cli"_s, {u"ls"_s, u"Node"_s});
            list.waitForFinished(2000);
            return list.readAllStandardOutput().count("PipeWire:Interface:Node");
        };
        const auto idle = nodes();
        Grabber grabber;
        const auto outputs = currentOutputs();
        QCOMPARE(outputs.size(), 2u);
        for (const auto& out : outputs) {
            qInfo() << "Stream on" << out.name << out.scale << out.logical << out.pixels;
            const QPoint origin = out.pixels.topLeft() + QPoint(151, 121);
            QProcess page;
            page.setProcessChannelMode(QProcess::ForwardedChannels);
            page.start(QCoreApplication::applicationFilePath(), {u"--page"_s, input,
                QString::number(origin.x()), QString::number(origin.y())});
            QVERIFY(page.waitForStarted());
            const auto stop = qScopeGuard([&] { page.terminate(); page.waitForFinished(2000); });
            const QRect region(out.pixels.topLeft() + QPoint(233, 171), QSize(611, 447));
            LayerImage own;
            own.image = QImage(90, 70, QImage::Format_ARGB32_Premultiplied);
            own.image.fill(Qt::red);
            own.place(region.topLeft() + QPoint(300, 200), true);
            desktop::get<desktop::Overlays>().change(&own,[](desktop::Role& role) { role.level = desktop::Role::Overlay; });
            own.show();
            QTRY_VERIFY(own.isExposed());
            const QPoint pointer = out.logical.topLeft() + (region.center() - out.pixels.topLeft()) / out.scale;
            route.move(pointer.x(), pointer.y());
            const auto expected = [&](bool hide) {
                std::vector<Output> frames;
                QString why;
                if (!freeze(frames, false, why, hide))
                    return QImage();
                for (const auto& o : frames) {
                    if (o.name == out.name)
                        return o.image.copy(region.translated(-o.pixels.topLeft()));
                }
                return QImage();
            };
            // 忙时页面映射得晚：等白底页面出现并且不再变化。
            QImage still;
            QTRY_VERIFY_WITH_TIMEOUT([&] {
                const QImage before = std::exchange(still, expected(true));
                int white = 0;
                for (int y = 0; y < still.height(); y += 8) {
                    for (int x = 0; x < still.width(); x += 8)
                        white += still.pixel(x, y) == qRgb(255, 255, 255);
                }
                return white > 2000 && before == still;
            }(), 6000);
            QVERIFY(still != expected(false));
            QTest::ignoreMessage(QtInfoMsg, "Long screenshot: continuous PipeWire frames");
            auto stream = grabber.stream(region);
            QVERIFY(nodes() > idle);
            auto frame = stream->next(0, 2000);
            QVERIFY(frame.number == 1 && !frame.image.isNull());
            QVERIFY(frame.image.save(screens.filePath(u"35-stream-"_s + out.name + u".png"_s)));
            QVERIFY(still.save(screens.filePath(u"35-single-"_s + out.name + u".png"_s)));
            QCOMPARE(frame.image, still);
            // 静止时不造帧；页面滚动后给出新画面。
            QVERIFY(stream->next(frame.number, 300).image.isNull());
            route.wheel(15);
            QTRY_VERIFY_WITH_TIMEOUT([&] {
                const auto next = stream->next(frame.number, 200);
                if (!next.image.isNull())
                    frame = next;
                return next.image.isNull() && frame.image != still && frame.image == expected(true);
            }(), 6000);
            stream.reset();
            QTRY_COMPARE_WITH_TIMEOUT(nodes(), idle, 2000);
        }
    }

    void fastScrolling()
    {
        const QString work = qEnvironmentVariable("WORK");
        const QDir data(work + u"/fast"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        const auto page = SamplePage::make(160);
        const QString input = data.filePath(u"page.png"_s), done = data.filePath(u"done"_s);
        QVERIFY(page.save(input));
        QProcess source;
        source.setProcessChannelMode(QProcess::ForwardedChannels);
        source.start(QCoreApplication::applicationFilePath(), {u"--page"_s, input, u"120"_s, u"110"_s, done});
        QVERIFY(source.waitForStarted());
        const auto stop = qScopeGuard([&] { source.terminate(); source.waitForFinished(2000); });
        route.move(370, 300);
        QTest::qWait(400);
        auto& ctrl = *app.m_capture;
        ctrl.triggerLong();
        QTRY_VERIFY(ctrl.m_reported);
        route.move(135, 130);
        route.button(true);
        route.move(560, 418);
        route.move(784, 609);
        QTest::ignoreMessage(QtInfoMsg, "Long screenshot: continuous PipeWire frames");
        route.button(false);
        QTRY_VERIFY(ctrl.m_long && ctrl.m_long->running());
        auto& run = *ctrl.m_long;
        QTRY_VERIFY_WITH_TIMEOUT(run.hasPreview(), 5000);
        route.move(391, 320);
        route.wheel(15);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(done), 8000);
        QFile took(done);
        QVERIFY(took.open(QIODevice::ReadOnly));
        const int elapsed = took.readAll().toInt();
        qInfo() << "Fast scroll" << SamplePage::kDistance << "px in" << elapsed << "ms";
        QVERIFY(elapsed > 0 && SamplePage::kDistance * 1000 / elapsed >= 3000);
        QTRY_VERIFY2_WITH_TIMEOUT(run.pictureHeight() == 480 + SamplePage::kDistance, qPrintable(run.diagnostics()), 5000);
        run.exportTo(LongCapture::Output::Copy);
        QTRY_VERIFY(!run.running() && !pendingJobs);
        const QImage result = clipboardImage().convertToFormat(QImage::Format_RGB32);
        QVERIFY(result.save(screens.filePath(u"36-fast-result.png"_s)));
        QCOMPARE(result, page.copy(15, 20, 650, 480 + SamplePage::kDistance));
    }

    void pictures()
    {
        const QDir data(qEnvironmentVariable("WORK") + u"/pictures"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        const auto image = sample();
        const QRect where({170, 150}, image.size());
        app.addToCollage(image, where);
        app.addToCollage(equation(), where);
        QTRY_VERIFY(app.m_collageWindow && app.m_collageWindow->isExposed());
        auto& model = app.collage();
        QCOMPARE(model.count(), 2);
        model.move(1, 0);
        model.setGap(14);
        QTRY_VERIFY(!model.preview().isNull());
        record(u"35-collage"_s);
        model.copy();
        QTRY_VERIFY(!pendingJobs);
        QTRY_VERIFY(clipboardImage().height() > image.height());
        app.closeCollage();
        app.m_settings.setCaptureLine(true);
        app.m_settings.setCaptureLineKey(u"none"_s);
        app.apply();
        route.move(460, 270);
        app.hangByUser(image, {});
        QTRY_VERIFY(app.m_line && app.m_line->revealed() && app.m_line->handle());
        QTRY_VERIFY(!app.m_line->window().cardRects().empty());
        const auto cards=app.m_line->window().cardRects();
        QCOMPARE(cards.size(),1u);
        // 截图编码也可能耗尽两秒展示期，先把指针移到卡片上方。
        route.move(cards.front().center().x(), 1);
        QTest::qWait(500);
        record(u"36-line"_s);
        QVERIFY(app.m_line->revealed());
        route.move(cards.front().center().x(), cards.front().center().y());
        QTest::qWait(700);
        record(u"37-zoom"_s);
        route.button(true);
        route.button(false);
        QTRY_COMPARE(clipboardImage().size(), image.size());
        route.move(340, 810);
        QTRY_VERIFY(!app.m_line->revealed());
        route.move(640, 0);
        QTRY_VERIFY(app.m_line->revealed());
        app.m_line->hideNow();
        const auto code = qrPicture(u"https://capture.example/qr"_s, 6);
        app.m_capture->platform->decode(code, where);
        QTRY_VERIFY(app.m_ocrWindow && app.m_ocrWindow->isExposed());
        QCOMPARE(app.captureOcr().link(), u"https://capture.example/qr"_s);
        record(u"38-qr"_s);
        app.closeCaptureOcr();
    }

    void recognition()
    {
        const QString root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
        if (!QFileInfo::exists(root + u"/"_s + QString(ocr::kVersion) + u"/.ready"_s))
            QSKIP("Use test.sh models to prepare the components");
        qputenv("WS_COMPONENTS_DIR", root.toUtf8());
        const auto clear = qScopeGuard([] { qunsetenv("WS_COMPONENTS_DIR"); });
        const QDir data(qEnvironmentVariable("WORK") + u"/recognition"_s);
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        const QImage image = sample();
        const QRect where({155, 193}, image.size());
        app.ocrPressed(image, 1, where);
        auto& reader = app.captureOcr();
        QTRY_VERIFY_WITH_TIMEOUT(!reader.busy(), 10000);
        QVERIFY2(reader.text().contains(u"2026"), qPrintable(reader.message()));
        QVERIFY(!reader.selectionBoxes(0, 6).isEmpty());
        QTRY_VERIFY(app.m_ocrWindow && app.m_ocrWindow->isExposed());
        auto* picture = app.m_ocrWindow->findChild<QQuickItem*>(u"ocrPicturePick"_s);
        auto* words = app.m_ocrWindow->findChild<QQuickItem*>(u"ocrWords"_s);
        QVERIFY(picture && words);
        QTRY_VERIFY(picture->isEnabled() && picture->width() > 0);
        const auto fromImage = [&](QPointF p) {
            return picture->mapToScene(p * (picture->width() / image.width())).toPoint();
        };
        drag(app.m_ocrWindow, fromImage({32, 42}), fromImage({204, 42}));
        QTRY_VERIFY(!words->property("selectedText").toString().isEmpty());
        const auto part = words->property("selectedText").toString();
        QVERIFY(!part.contains(u"2026"));
        record(u"24-ocr"_s);
        words->forceActiveFocus();
        QTest::keyClick(app.m_ocrWindow, Qt::Key_C, Qt::ControlModifier);
        QTRY_COMPARE(pendingJobs.load(), 0);
        QCOMPARE(readSelection("text/plain").bytes, part.toUtf8());
        click(app.m_ocrWindow, u"copyAllWords"_s);
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(readSelection("text/plain").bytes.contains("2026"));
        reader.translate(reader.text());
        if (qEnvironmentVariableIsSet("LINUXSHUN_OFFLINE")) {
            QTRY_VERIFY_WITH_TIMEOUT(!reader.translating(),12000);
            QVERIFY2(reader.translation().contains(u"2026"),qPrintable(reader.translationNote()));
            record(u"25-translate-offline"_s);
        } else {
            QTRY_COMPARE(reader.translationNeeds(), u"service"_s);
            record(u"25-translate-setup"_s);
        }
        app.closeCaptureOcr();
        QImage table(640, 220, QImage::Format_RGB32);
        table.fill(Qt::white);
        {
            QPainter p(&table);
            QFont font;
            font.setPixelSize(26);
            p.setFont(font);
            for (int i = 0; i < 12; ++i) {
                const QRect cell(14 + i % 3 * 200, 10 + i / 3 * 50, 200, 50);
                p.drawRect(cell);
                p.drawText(cell, Qt::AlignCenter, QString::number(i+1024));
            }
        }
        app.ocrPressed(table, 1, where);
        QTRY_VERIFY_WITH_TIMEOUT(!reader.busy(), 10000);
        QVERIFY(!reader.table().isEmpty());
        record(u"26-table"_s);
        QCOMPARE(panelRect(app.m_ocrWindow).size(), app.m_ocrWindow->size());
        click(app.m_ocrWindow, u"copyTable"_s);
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(readSelection("text/html").bytes.contains("<table"));
        QVERIFY(readSelection("text/plain").bytes.contains('\t'));
        app.closeCaptureOcr();
        auto* pin = app.pins().pin(image, where.topLeft());
        QVERIFY(pin);
        pin->beginTextPick();
        QTRY_VERIFY_WITH_TIMEOUT(pin->hasRecognizedLines(), 5000);
        route.move(171, 203);
        route.button(true);
        route.move(380, 237);
        route.move(688, 259);
        route.button(false);
        QTRY_VERIFY(pin->pickedText().contains(u"2026"));
        QTRY_COMPARE(pendingJobs.load(), 0);
        QCOMPARE(readSelection("text/plain").bytes, pin->pickedText().toUtf8());
        pin->selectAllText();
        QVERIFY(pin->pickedText().contains(u"2026"));
        record(u"27-pin-words"_s);
        CaptureKeys keys;
        keys.set(KeyAction::PinClose, QKeyCombination(Qt::Key_F10));
        pin->setKeys(keys);
        QTest::keyClick(reinterpret_cast<QWindow*>(pin->hwnd()), Qt::Key_Escape);
        QVERIFY(!pin->textMode());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QFile file(data.filePath(u"linuxshun.ini"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const bool offline=qEnvironmentVariableIsSet("LINUXSHUN_OFFLINE");
        if (offline) file.write("[Plugin.linuxshun.translate]\nSetting.provider=local\n");
        else file.write("[Plugin.linuxshun.translate]\nSetting.provider=openai\nSetting.endpoint=http://127.0.0.1:" +
            QByteArray::number(server.serverPort()) + "/v1\nSetting.model=example\n");
        file.close();
        connect(&server, &QTcpServer::newConnection, &app, [&] {
            auto* socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                const QByteArray request = socket->peek(socket->bytesAvailable());
                if (!request.contains("\r\n\r\n"))
                    return;
                QVERIFY(request.startsWith("POST /v1/chat/completions"));
                socket->readAll();
                const auto body = QByteArray(R"({"choices":[{"message":{"content":"截图工具"}}]})");
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        app.translatePin(pin, false);
        QTRY_VERIFY_WITH_TIMEOUT(pin->translationShown(), 8500);
        QVERIFY(pin->translatedImage() != pin->originalImage());
        if (offline) {
            qInfo()<<"Offline capture translation"<<pin->translatedWords();
            QVERIFY(pin->translatedWords().contains(u"2026") && pin->translatedWords().contains(u"table",Qt::CaseInsensitive) && pin->translatedWords().contains(u"test",Qt::CaseInsensitive));
        } else QVERIFY(pin->translatedWords().contains(u"截图工具"));
        record(u"28-translation"_s);
        pin->showOtherSide();
        QVERIFY(!pin->translationShown());
        pin->close();
    }

    void formulaClipboard()
    {
        const QString root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
        qputenv("WS_COMPONENTS_DIR", root.toUtf8());
        const auto clear = qScopeGuard([] { qunsetenv("WS_COMPONENTS_DIR"); });
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), qEnvironmentVariable("WORK") + u"/formula"_s);
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        const QRect where({155, 193}, sample().size());
        if (ocr::formulaModel().isEmpty())
            QSKIP("Use test.sh models to prepare formula recognition");
        app.showFormula(equation(), where);
        auto& formula = app.captureFormula();
        QTRY_VERIFY_WITH_TIMEOUT(!formula.busy(), 15000);
        auto normalized = formula.latex();
        normalized.remove(u' ').remove(u'{').remove(u'}');
        QCOMPARE(normalized, u"x^2+y^2=z^2"_s);
        record(u"29-formula"_s);
        formula.setFormat(u"latex"_s);
        formula.copy(formula.latex());
        QTRY_COMPARE(pendingJobs.load(), 0);
        QCOMPARE(readSelection("text/plain").bytes, formula.latex().toUtf8());
        formula.setFormat(u"word"_s);
        formula.copy(formula.latex());
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(readSelection("application/mathml+xml").bytes.contains("<math"));
        QVERIFY(formula.exportPicture(formula.latex(), u"copy"_s, app.m_formulaWindow));
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(!clipboardImage().isNull());
        const auto display = qgetenv("WAYLAND_DISPLAY");
        const auto restore = qScopeGuard([&] { qputenv("WAYLAND_DISPLAY", display); });
        qputenv("WAYLAND_DISPLAY", "missing");
        QTest::keyClick(app.m_formulaWindow, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(pendingJobs.load(), 0);
        QVERIFY(app.m_formulaWindow->isVisible());
        QVERIFY(app.m_formulaWindow->property("noticeFailed").toBool());
        QVERIFY(!formula.latex().isEmpty());
        qputenv("WAYLAND_DISPLAY", display);
        QTest::keyClick(app.m_formulaWindow, Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(!app.m_formulaWindow->isVisible());
        QVERIFY(readSelection("application/mathml+xml").bytes.contains("<math"));
        app.closeFormula();
    }

    void models()
    {
        if (!qEnvironmentVariableIsSet("MODEL_TEST"))
            QSKIP("Explicit model installation test only");
        const QString root = screens.absoluteFilePath(u"../components"_s);
        qputenv("WS_COMPONENTS_DIR", QDir::cleanPath(root).toUtf8());
        Protocol channel({});
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), qEnvironmentVariable("WORK") + u"/data"_s);
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        auto image = sample();
        const QRect where({110, 100}, image.size());
        app.showCaptureOcr(image, 1, where);
        QVERIFY(app.m_ocrWindow);
        QTRY_VERIFY(app.m_ocrWindow->isExposed());
        if (app.captureOcr().needsPackage()) {
            record(u"20-install"_s);
            click(app.m_ocrWindow, u"setupEnhancedOcr"_s);
            QTRY_VERIFY(app.m_settingsWindow && app.m_settingsWindow->isExposed());
            QTest::qWait(400);
            click(app.m_settingsWindow, u"downloadEnhancedOcr"_s);
            record(u"21-download"_s);
            QTRY_VERIFY_WITH_TIMEOUT(!app.readerPackage()->busy(), 120000);
            QVERIFY2(CaptureOcr::available(), qPrintable(app.readerPackage()->status()));
            app.m_settingsWindow->hide();
        }
        QTRY_VERIFY_WITH_TIMEOUT(!app.captureOcr().busy(), 8000);
        QVERIFY2(!app.captureOcr().text().isEmpty(), qPrintable(app.captureOcr().message()));
        app.closeCaptureOcr();
        app.showFormula(equation(), where);
        QVERIFY(app.m_formulaWindow);
        QTRY_VERIFY(app.m_formulaWindow->isExposed());
        auto& formula = app.captureFormula();
        if (!formula.modelReady()) {
            record(u"22-formula-setup"_s);
            click(app.m_formulaWindow, u"formulaModelDownload"_s);
            record(u"23-formula-download"_s);
            QTRY_VERIFY_WITH_TIMEOUT(formula.modelReady() || !formula.modelStatus().isEmpty(), 180000);
            QVERIFY2(formula.modelReady(), qPrintable(formula.modelStatus()));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!formula.latex().isEmpty(), 20000);
    }
    // 截图设置里的录制框：脚本不报错，功能键和被系统占用的 Meta 组合都能录下并保存。
    void recorders()
    {
        Protocol channel({});
        QStringList warnings;
        const QDir data(qEnvironmentVariable("WORK") + u"/data-recorders"_s);
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone = true;
        app.start({}, false);
        connect(&app.m_qml, &QQmlEngine::warnings, &app, [&](const QList<QQmlError>& list) {
            for (const auto& warning : list) warnings.append(warning.toString());
        });
        app.m_settings.setCaptureHotkey(u"Ctrl+Alt+F11"_s);
        app.showSettings();
        auto* window = app.m_settingsWindow.data();
        QVERIFY(window);
        QTRY_VERIFY(window->isExposed());
        window->requestActivate();
        QTRY_VERIFY(window->isActive());
        QQuickItem* recorder = nullptr;
        const std::function<void(QQuickItem*)> find = [&](QQuickItem* item) {
            if (QByteArrayView(item->metaObject()->className()).startsWith("HotkeyRecorder_")
                && item->property("hotkey").toString() == u"Ctrl+Alt+F11") recorder = item;
            for (auto* child : item->childItems()) find(child);
        };
        QTRY_VERIFY((find(window->contentItem()), recorder));
        QAction holder;
        holder.setObjectName(u"holder"_s);
        holder.setProperty("componentName", u"fixture"_s);
        QVERIFY(KGlobalAccel::self()->setShortcut(&holder, {QKeySequence(u"Meta+Ctrl+T"_s)}, KGlobalAccel::NoAutoloading));
        int stolen = 0;
        connect(&holder, &QAction::triggered, this, [&] { ++stolen; });
        const auto record = [&](std::initializer_list<uint32_t> keys, const QString& expected) {
            recorder->forceActiveFocus();
            QTRY_VERIFY(recorder->property("recording").toBool());
            QTest::qWait(120);
            route.chord(keys);
            QTRY_COMPARE_WITH_TIMEOUT(app.m_settings.captureHotkey(), expected, 1500);
        };
        record({KEY_F1}, u"F1"_s);
        record({KEY_F12}, u"F12"_s);
        record({KEY_LEFTMETA, KEY_LEFTCTRL, KEY_T}, u"Win+Ctrl+T"_s);
        QCOMPARE(stolen, 0);
        // 录完即归还，系统快捷键照常。
        QTRY_VERIFY(!recorder->property("recording").toBool());
        QTest::qWait(120);
        route.chord({KEY_LEFTMETA, KEY_LEFTCTRL, KEY_T});
        QTRY_COMPARE_WITH_TIMEOUT(stolen, 1, 1500);
        KGlobalAccel::self()->removeAllShortcuts(&holder);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(u'\n')));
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
        // 切换分组后会重新排版。按滚动视口中的实际位置确认命中，只点击一次。
        auto* settings = app.m_settingsWindow.data();
        QPoint point;
        const auto ready = [&] {
            const auto center = toggle->boundingRect().center();
            const auto local = toggle->mapToItem(flick, center);
            if (!flick->contains(local)) {
                const auto y = flick->property("contentY").toReal() + local.y() - flick->height() / 2;
                flick->setProperty("contentY", y);
                return false;
            }
            const auto target = toggle->mapToScene(center).toPoint();
            if (point == target && toggle->property("hovered").toBool())
                return true;
            point = target;
            QTest::mouseMove(settings, point);
            return false;
        };
        QVERIFY2(QTest::qWaitFor(ready, 1000), "Capture key hints switch did not receive the pointer");
        const bool hints = app.m_settings.options().keyHints;
        QTest::mouseClick(settings, Qt::LeftButton, {}, point);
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
        QCOMPARE(ctrl.m_overlays.front().window.data(),firstOverlay);
        QVERIFY(QFileInfo::exists(path));
        QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.join(u'\n')));
    }

    void displays()
    {
        Protocol channel({});
        QStringList qmlWarnings;
        const QDir data(qEnvironmentVariable("WORK") + u"/displays"_s);
        QVERIFY(QDir().mkpath(data.path()));
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), data.path());
        app.standalone=true;
        app.start({},false);
        auto& ctrl=*app.m_capture;
        capture=&app;
        connect(&app.m_qml,&QQmlEngine::warnings,&app,[&](const QList<QQmlError>& warnings) {
            for (const auto& warning : warnings) qmlWarnings.append(warning.toString());
        });
        app.showSettings();
        QTRY_VERIFY(app.m_settingsWindow && app.m_settingsWindow->isExposed());
        QImage sample(240, 120, QImage::Format_RGB32);
        sample.fill(Qt::cyan);
        const auto path=writePictureCopy(sample,data.filePath(u"copied"_s));
        QVERIFY(!path.isEmpty());
        QVERIFY(copyFileToClipboard(path));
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
        auto* firstOverlay=ctrl.m_overlays.front().window.data();
        QVERIFY(firstOverlay);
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
        full.start(QCoreApplication::applicationDirPath() + u"/LinuxShunCapture"_s, {u"--fullscreen"_s});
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

    // GNOME 一类桌面：浮层是普通窗口，也没有后台写剪贴板的接口。
    void plainDesktop()
    {
        route.move(400, 210);
        QVERIFY(!(desktop::get<desktop::Overlays>().features() & desktop::Overlays::Position));
        Protocol channel({});
        const QDir dir(qEnvironmentVariable("WORK") + u"/plain"_s);
        CaptureApp app(channel, QCoreApplication::applicationDirPath(), dir.path());
        app.standalone = true;
        app.start({}, false);
        capture = &app;
        auto& ctrl = *app.m_capture;
        for (int round = 0; round < 3; ++round) {
            // 普通窗口可能要不到键盘，用真实指针拖动，点下去就得到焦点。
            ctrl.trigger();
            QTRY_VERIFY_WITH_TIMEOUT(ctrl.m_reported, 3000);
            overlay = ctrl.m_overlays.front().window;
            const QPoint to(700 + 40 * round, 410);
            route.move(125, 110);
            route.button(true);
            route.move(400, 260);
            route.move(to.x(), to.y());
            QTRY_COMPARE(ctrl.m_session.selectionRect().bottomRight(), to);
            route.button(false);
            QTRY_VERIFY(overlay->activeFocusItem());
            QTest::qWait(50);
            const auto want = ctrl.m_session.selectionRect().size();
            bool copied = false;
            key(Qt::Key_Return);
            capture::afterCopy(this, [&](bool ok) { copied = ok; });
            QTRY_VERIFY_WITH_TIMEOUT(copied, 8000);
            QCOMPARE(clipboardImage().size(), want);
        }
        // 复制成功就不该留下保底的贴图。
        QVERIFY(!app.m_pins || !app.m_pins->count());
        // 提示卡不能抢走贴图的焦点，否则两个窗口来回切换，并在切换途中销毁。
        for (int round = 0; round < 3; ++round) {
            auto* pin = app.pins().pin(sample(), {260, 200}, true, {});
            QVERIFY(pin);
            auto* surface = reinterpret_cast<LayerImage*>(pin->hwnd());
            QTRY_VERIFY(surface->isActive() && app.m_pins->keyCardShown());
            QSignalSpy switched(surface, &QWindow::activeChanged);
            QTest::qWait(400);
            QVERIFY(surface->isActive() && app.m_pins->keyCardShown());
            QCOMPARE(switched.size(), 0);
            pin->close();
            QTRY_COMPARE(app.m_pins->count(), 0);
        }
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
        ctrl.m_session.act(int(CaptureSession::Action::Record));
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
            QTRY_VERIFY_WITH_TIMEOUT(!o.window->isVisible(), 500); // 压暗层淡出约 100 毫秒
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
        app.m_editor->act(int(CaptureSession::Action::Ocr));
        QVERIFY(app.m_editor->isOpen());
        QVERIFY(app.m_ocrWindow);
        app.closeCaptureOcr(true);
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
        host.supersede=true;
        QVERIFY(copyText(u"newer clipboard"_s));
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
        QTest::qWait(450);
        QCOMPARE(readSelection().bytes,QByteArray("newer clipboard"));
        host.send({{u"method"_s, u"shutdown"_s}, {u"id"_s, 77}});
        QVERIFY(host.process.waitForFinished(3500));
        host.drain();
        QCOMPARE(host.process.exitCode(), 0);
        QVERIFY(host.releases > 0);
    }

    void singleInstance()
    {
        const auto program = QCoreApplication::applicationDirPath() + u"/LinuxShunCapture"_s;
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
        QVERIFY(copySync('S',"invite"));
        QVERIFY(readSelection({},{},true).bytes.isEmpty());
        QCOMPARE(readSelection().bytes,QByteArray("invite"));
        QVERIFY(copySync('T',"received"));
        const auto shared=readSelection({},{},true);
        QCOMPARE(shared.origin,u"sync:local"_s);
        QCOMPARE(shared.bytes,QByteArray("received"));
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
        plugin.start(QCoreApplication::applicationDirPath() + u"/LinuxShunCapture"_s, {u"--plugin"_s});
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
        QCOMPARE(responses[1].value(u"name"_s).toString(), u"linuxshun.capture"_s);
        QVERIFY(!responses[2].value(u"items"_s).toArray().isEmpty());
        QVERIFY(!responses[3].value(u"items"_s).toArray().isEmpty());
        QVERIFY(responses[5].value(u"pinned"_s).toBool());


    }
};
#include "Review.inc"
#include "MediaFlow.inc"
}

int main(int argc, char** argv)
{
    if (!ws::captureplugin::NestedInput::isolated())
        return 2;
    QApplication app(argc, argv);
    if (app.arguments().contains(u"--recording-worker"_s)) return ws::capture::recording::recordingWorkerMain();
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationDisplayName(u"LinuxShun"_s);
    app.setDesktopFileName(u"org.linuxshun.capture.flow"_s);
    if (app.arguments().value(1) == u"--clipboard-owner")
        return ws::capture::serveClipboard(app.arguments().value(2));
    if (app.arguments().value(1) == u"--motion") {
        ws::captureplugin::MotionPage window;
        if (app.arguments().contains(u"--windowed"_s)) {
            window.resize(800,560);
            window.show();
        } else window.showFullScreen();
        return app.exec();
    }
    if (app.arguments().value(1) == u"--coordinates") return ws::captureplugin::showCoordinates(app);
    if (app.arguments().value(1) == u"--test-portal") {
        ws::captureplugin::TestPortal portal;
        return portal.start() ? app.exec() : 4;
    }
    if (app.arguments().value(1) == u"--page") {
        const auto args = app.arguments();
        const QPoint origin = args.size() > 4 ? QPoint(args.at(3).toInt(), args.at(4).toInt()) : QPoint(120, 110);
        ws::captureplugin::SamplePage page(args.value(2), origin, args.value(5));
        return app.exec();
    }
    app.setProperty("standaloneCapture", true);
    ws::captureplugin::registerCaptureTypes();
    ws::captureplugin::CaptureFlow flow;
    flow.screens = app.arguments().at(1);
    const auto test = qEnvironmentVariable("CAPTURE_TEST");
    if (test.isEmpty()) {
        return QTest::qExec(&flow, 1, argv);
    }
    return QTest::qExec(&flow, QStringList{u"capture_flow"_s} + test.split(u','));

}
#include "CaptureFlow.moc"
