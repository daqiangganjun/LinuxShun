#include <KGlobalAccel>
#include "Desktop.h"
#include <LayerShellQt/Window> // 测试直接核对合成器收到的角色
#include "desktop/Report.h"
#include "WebDav.h"
#include "FileIndex.h"
#include "../desktop/Overlays.h"
#include "../desktop/Select.h"
#include "ClipboardActions.h"
#include "Backup.h"
#include "FilePreview.h"
#include "Placement.h"
#include "DropPie.h"
#include "PiePlatform.h"
#include "platform/PageRead.h"
#include "PluginGallery.h"
#include "Install.h"
#include "../sandbox/Sandbox.h"
#include "Switches.h"
#include <QJsonArray>
#include <QDirIterator>
#include "HealthMonitor.h"
#include "MissingFiles.h"
#include "platform/WindowSearch.h"
#include <QtCore/private/qzipreader_p.h>
#include "ThumbnailHost.h"
#include "VideoView.h"
#include "miniz.h"
#include "PictureWrite.h"
#include "McpTools.h"
#include <QFileDialog>
#include "platform/Shell.h"
#include <QMessageBox>
#include <QPushButton>
#include <QApplication>
#include <linux/input-event-codes.h>
#include "platform/IniStore.h"
#include <QPainter>
#include <QDesktopServices>
#include "platform/ContentOpen.h"
#include "Crawler.h"
#include "PosixPath.h"
#include "IdleProbe.h"
#include "DesktopSearch.h"
#include "clipboard/Restore.h"
#include "clipboard/Exports.h"
#include "clipboard/WinV.h"
#include <unistd.h>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QDBusInterface>
#include <QDBusReply>
#include <QEventLoop>
#include <QProcess>
#include <QQuickItem>
#include <QClipboard>
#include <QMimeData>
#include <QSemaphore>
#include "Credentials.h"
#include "ResultModel.h"
#include <QScopeGuard>
#include <QLockFile>
#include <QStandardPaths>
#include <QFile>
#include <QSaveFile>
#include <sys/resource.h>

using namespace Qt::StringLiterals;
namespace ws {
class ActivationTarget final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Application")
public:
    bool activated=false;
public slots:
    void Activate(const QVariantMap&) { activated=true; }
};
class TestFileManager final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")
public:
    QStringList items;
public slots:
    void ShowItems(const QStringList& urls, const QString&) { items = urls; }
};
class TestNotifications final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
public:
    using QObject::QObject;
    int count = 0;
    QStringList titles;
signals:
    void ActionInvoked(uint, const QString&);
public slots:
    QStringList GetCapabilities() { return {u"body"_s}; }
    uint Notify(const QString&, uint, const QString&, const QString& title, const QString&, const QStringList&, const QVariantMap&, int)
    {
        titles << title;
        return ++count;
    }
    void CloseNotification(uint) {}
};
class TestTray final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")
    Q_PROPERTY(int ProtocolVersion READ protocol CONSTANT)
    Q_PROPERTY(bool IsStatusNotifierHostRegistered READ registered CONSTANT)
public:
    int protocol() const { return 0; }
    bool registered() const { return true; }
    QString service;
    QUrl intercepted;
public slots:
    void testLink(const QUrl& url) { intercepted=url; qInfo("Intercepted private test link"); }
    void RegisterStatusNotifierItem(const QString& name) { service = name; }
signals:
    void StatusNotifierHostRegistered();
    void StatusNotifierHostUnregistered();
};
static TestTray* watcher = nullptr;
static bool testProfile()
{
    const auto root = qEnvironmentVariable("WORK");
    if (qgetenv("LINUXSHUN_APP_TEST") == "config")
        return Settings::profile().isEmpty() && Settings::dataDir().startsWith(root + u"/home/"_s);
    return Settings::profile() == root + u"/profile"_s;
}
void startTestTray()
{
    if (!isolatedTest() || !qEnvironmentVariableIsSet("LINUXSHUN_APP_TEST")
        || !testProfile()) return;
    watcher = new TestTray;
    watcher->setParent(qApp);
    auto bus = QDBusConnection::sessionBus();
    if (!bus.registerObject(u"/org/freedesktop/Notifications"_s, new TestNotifications(watcher), QDBusConnection::ExportAllSlots|QDBusConnection::ExportAllSignals)
        || !bus.registerService(u"org.freedesktop.Notifications"_s))
        qFatal("Cannot register test notifications");
    if (!bus.registerObject(u"/StatusNotifierWatcher"_s, watcher, QDBusConnection::ExportAllContents)
        || !bus.registerService(u"org.kde.StatusNotifierWatcher"_s))
        qFatal("Cannot register test tray");
}
namespace {
#include "docFixtures.inc"
void waitMs(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
bool until(auto predicate, int timeout = 4500)
{
    QDeadlineTimer timer(timeout);
    while (!predicate() && !timer.hasExpired()) waitMs(25);
    return predicate();
}
void key(QWindow* window, int code, Qt::KeyboardModifiers modifiers = {}, const QString& text = {})
{
    for (auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent event(type, code, modifiers, text);
        QCoreApplication::sendEvent(window, &event);
    }
}
bool input(const QString& mode)
{
    QProcess device;
    device.setProcessChannelMode(QProcess::ForwardedChannels);
    device.start(qEnvironmentVariable("INPUT_TOOL", QCoreApplication::applicationDirPath() + u"/../app/nested_input"_s), {mode});
    return device.waitForStarted() && until([&] { return device.state() == QProcess::NotRunning; }) && device.exitCode() == 0;
}
quint64 sendDouble()
{
    QProcess device;
    device.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    device.start(qEnvironmentVariable("INPUT_TOOL", QCoreApplication::applicationDirPath() + u"/../app/nested_input"_s), {u"timed"_s});
    if (!device.waitForStarted() || !until([&]{return device.state()==QProcess::NotRunning;}) || device.exitCode()) return 0;
    return device.readAllStandardOutput().trimmed().toULongLong();
}
bool invoke(int id)
{
    const auto service = u"org.kde.kglobalaccel"_s;
    QDBusInterface manager(service, u"/kglobalaccel"_s, u"org.kde.KGlobalAccel"_s);
    QDBusReply<QDBusObjectPath> path = manager.call(u"getComponent"_s, instanceId());
    if (!path.isValid()) { qWarning() << path.error(); return false; }
    QDBusInterface component(service, path.value().path(), service + u".Component"_s);
    QDBusReply<void> reply = component.call(u"invokeShortcut"_s, u"open%1"_s.arg(id));
    if (!reply.isValid()) qWarning() << reply.error();
    waitMs(85);
    return reply.isValid();
}
bool second(const QStringList& args, const QString& profile = Settings::profile())
{
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.remove(u"LINUXSHUN_APP_TEST"_s);
    process.setProcessEnvironment(environment);
    process.start(QCoreApplication::applicationFilePath(), QStringList{u"--profile"_s, profile} + args);
    if (!process.waitForStarted() || !until([&]{return process.state() == QProcess::NotRunning;}, 6500)) return false;
    if (process.exitCode()) qWarning() << process.readAllStandardError();
    return process.exitCode() == 0;
}
}
static std::vector<plugin::Host::AppTool> observed;
void observeAppTools(const std::vector<plugin::Host::AppTool>& tools) { observed = tools; }
class DesktopTest {
public:
#include "clipboard/Live.inc"
    static bool checkLauncher(App& app)
    {
        auto* window=app.m_window.data();
        if (!window || !window->isVisible() || !window->isExposed() || app.m_prewarming.load()) return true;
        auto* screen=window->screen();
        const auto area=screen->availableGeometry();
        const auto margins=LayerShellQt::Window::get(window)->margins();
        const QRect frame(screen->geometry().topLeft()+QPoint(margins.left(),margins.top()),window->size());
        const bool panel=app.m_launcher->panel();
        const auto expected=app.m_placement->panelFilled()?area:app.m_placement->panelRect(screen);
        if (area.contains(frame) && (!panel || (frame==expected
            && frame.size().expandedTo(QSize(640,360).boundedTo(area.size()))==frame.size()))) return true;
        qCritical()<<"Installed launcher geometry mismatch"<<frame<<area<<panel<<expected;
        return false;
    }

    static void watchIntegration(App* app)
    {
        const auto base=qEnvironmentVariable("WORK");
        if (base.isEmpty() || !Settings::dataDir().startsWith(base+u"/home/"_s)
                || QCoreApplication::applicationFilePath()!=base+u"/prefix/bin/linuxshun"_s) return;
        auto* timer=new QTimer(app);
        QObject::connect(timer,&QTimer::timeout,app,[app,base,before=QByteArray()]() mutable {
            auto* launcher=app->m_launcher.get();
            if (!launcher || !app->m_window || app->m_desktop->stopping) return;
            auto* preview=app->m_standalonePreview.get();
            const bool shown=preview && preview->window() && preview->window()->isExposed();
            QJsonArray rows;
            for(int i=0;i<qMin(8,launcher->results()->count());++i) rows.append(launcher->results()->at(i)->name);
            const auto bytes=QJsonDocument(QJsonObject{
                {u"query"_s,launcher->query()},{u"folder"_s,launcher->folderFilter()},{u"rows"_s,rows},
                {u"launcher"_s,app->m_window->isExposed() && app->m_window->isActive()},
                {u"panel"_s,launcher->panel()},{u"filled"_s,app->m_placement->panelFilled()},
                {u"screen"_s,app->m_window->screen()->name()},
                {u"preview"_s,shown?preview->path():QString()},{u"title"_s,shown?preview->name():QString()}})
                .toJson(QJsonDocument::Compact);
            if (before==bytes) return;
            QSaveFile file(base+u"/view.json"_s);
            if (file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit()) before=bytes;
        });
        timer->start(65);
    }
    static bool run(App& app)
    {
        auto& d = *app.m_desktop;
        auto* w = app.m_window.data();
        auto* launcher = app.m_launcher.get();
        const auto work = qEnvironmentVariable("WORK");
        const auto visible = [w] { return w && w->isVisible() && w->isExposed() && w->isActive(); };
        const auto hidden = [w] { return !w->isVisible(); };
#define VERIFY(test) do { if (!(test)) { qCritical() << "Desktop test failed" << __LINE__ << #test << w << w->isVisible() << w->isActive() << w->size() << qApp->focusWindow() << launcher->query() << launcher->results()->count() << d.shortcuts.keys() << d.errors; return false; } } while (false)
        const auto mode = qgetenv("LINUXSHUN_APP_TEST");
#include "ToolFlow.inc"
#include "HostFlow.inc"
#include "PreviewFlow.inc"
#include "PageFlow.inc"
#include "../network/ShareFlow.inc"
#include "FocusFlow.inc"
#include "SearchFlow.inc"
#include "BareFlow.inc"
#include "InstalledMedia.inc"
#include "../gestures/HostTest.inc"
#include "InstalledFlow.inc"
#include "ReviewFlow.inc"
        if (mode.startsWith("clipboard")) return clipboard(app, mode);
        if (mode == "config") {
            const auto disk = work + u"/fixed"_s, removable = work + u"/usb"_s, other = work + u"/second"_s;
            const auto folder = disk + u"/files"_s, usb = removable + u"/selected"_s;
            VERIFY(QDir().mkpath(folder) && QDir().mkpath(usb) && QDir().mkpath(other));
            const QList<LinuxVolume> volumes{{disk,false},{other,false},{removable,true}};
            auto verify = [&](QString scope, std::optional<QStringList> selected, bool external, QStringList want) {
                auto settings = app.m_settings;
                settings.indexScope = scope;
                settings.indexFolders = {folder,usb};
                settings.selectedDrives = selected;
                settings.includeRemovableDrives = external;
                IndexService::Options options;
                options.extraFolders = {usb.toStdWString()};
                selectRoots(options, settings, volumes);
                if (!options.folders || !options.extraFolders.empty()) return false;
                IndexService index(work + u"/matrix"_s, std::move(options));
                index.start();
                const bool ready = until([&]{return index.state()==IndexService::State::Ready;});
                QStringList got;
                for (const auto& root : index.volumeRoots()) got.append(QString::fromStdWString(root));
                index.shutdown();
                got.sort();
                want.sort();
                if (got!=want) qWarning() << "Index selection" << scope << got << want;
                return ready && got == want;
            };
            VERIFY(verify(u"auto"_s, {}, false, {folder}));
            VERIFY(verify(u"folders"_s, QStringList{removable}, true, {usb}));
            VERIFY(verify(u"drives"_s, {}, false, {disk,other}));
            VERIFY(verify(u"drives"_s, QStringList{other}, true, {other}));
            VERIFY(verify(u"drives"_s, QStringList{}, true, {}));
            VERIFY(Settings::filePath().startsWith(work + u"/dotfiles/"_s));
            VERIFY(app.m_settings.terminal == u"kitty");
            app.m_settings.hotkey = u"Alt+F9"_s;
            VERIFY(app.m_settings.saveChecked());
            const auto archive = work + u"/portable.zip"_s;
            auto package = backupfiles::pack(backupfiles::collect(Settings::filePath(), Settings::dataDir()),
                qApp->applicationVersion(), QDateTime::currentDateTime());
            VERIFY(backupfiles::exportTo(archive, package).isEmpty());
            auto restore = profile::Restore::create(Settings::dataDir());
            VERIFY(restore && restore->extract(archive).isEmpty());
            VERIFY(restore->confirm(backupfiles::Part::Settings).isEmpty());
            app.m_settings.hotkey = u"Alt+F10"_s;
            VERIFY(app.m_settings.saveChecked());
            VERIFY(profile::consume(Settings::dataDir(), Settings::filePath()).isEmpty());
            VERIFY(QSettings(Settings::filePath(), QSettings::IniFormat).value(u"Launcher/Hotkey"_s).toString() == u"Alt+F9");
            qInfo("Linked configuration root persisted, backed up and restored");
            return true;
        }
        if (mode == "release") {
            QTcpServer feed;
            VERIFY(feed.listen(QHostAddress::LocalHost));
            const auto base = u"http://127.0.0.1:%1/"_s.arg(feed.serverPort());
            qputenv("LINUXSHUN_UPDATE_FEED", (base + u"latest"_s).toLatin1());
            int calls = 0;
            QObject::connect(&feed, &QTcpServer::newConnection, &feed, [&] {
                auto* socket = feed.nextPendingConnection();
                ++calls;
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, base] {
                    socket->readAll();
                    const auto notes = u"Test ![x](%1track) <img src='%1image'>\n\n## What's new\n- ![y](%1icon)"_s.arg(base);
                    const auto bytes = QJsonDocument(QJsonObject{{u"tag_name"_s,u"v9.0.0.1"_s},{u"body"_s,notes}}).toJson();
                    socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(bytes.size()) + "\r\n\r\n" + bytes);
                    socket->disconnectFromHost();
                });
            });
            app.m_updater->check(true);
            VERIFY(until([&] {return app.m_settingsWindow && app.m_settingsWindow->isExposed()
                && app.m_settingsWindow->property("modalOpen").toBool();}, 9000));
            waitMs(420);
            VERIFY(app.m_updater->summary().contains(u"Test") && !app.m_updater->summary().contains(base));
            VERIFY(app.m_settingsWindow->grabWindow().save(work + u"/release.png"_s));
            VERIFY(calls == 1);
            qInfo("Release dialog had no secondary requests");
            return true;
        }
        if (mode == "service" || mode == "crash") {
            VERIFY(d.shortcuts.contains(1));
            QFile marker(work + u"/bound"_s);
            VERIFY(marker.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            marker.close();
            if (mode == "crash") return true;
            VERIFY(until([&] { return QFileInfo::exists(work + u"/daemon-ready"_s); }, 10000));
            VERIFY(until([&] { return !KGlobalAccel::self()->globalShortcut(instanceId(), u"open1"_s).isEmpty(); }, 6500));
            waitMs(500);
            VERIFY(invoke(1) && until(visible));
            qInfo("KGlobalAccel service restart passed");
            return true;
        }
        if (mode == "afterkill") {
            VERIFY(d.shortcuts.contains(4) && !d.shortcuts.contains(1));
            VERIFY(KGlobalAccel::self()->globalShortcut(instanceId(), u"open1"_s).isEmpty());
            VERIFY(input(u"double"_s) && until(visible));
            qInfo("Stale registrations removed after SIGKILL");
            return true;
        }
        if (mode == "conflict") {
            VERIFY(!d.shortcuts.contains(4) && !d.errors.value(4).isEmpty());
            VERIFY(until([] { return watcher->findChild<TestNotifications*>()->count > 0; }));
            VERIFY(second({u"--quit"_s}, work + u"/legacy"_s));
            VERIFY(until([&] {return d.shortcuts.contains(4);}, 8000));
            VERIFY(input(u"double"_s) && until(visible));
            qInfo("Ctrl ownership conflict and retry passed");
            return true;
        }
        if (mode == "measure" || mode == "quota") {
            rusage start{},end{};
            ::getrusage(RUSAGE_SELF,&start);
            QElapsedTimer clock;
            clock.start();
            VERIFY(until([&]{return app.m_index->state()==IndexService::State::Ready && !app.m_index->isRefreshing();},45000));
            const auto ms=clock.elapsed();
            ::getrusage(RUSAGE_SELF,&end);
            auto cpu=[](timeval t){return t.tv_sec * 1000000LL + t.tv_usec;};
            const auto us=cpu(end.ru_utime)-cpu(start.ru_utime)+cpu(end.ru_stime)-cpu(start.ru_stime);
            int watches=0;
            const QDir info(u"/proc/self/fdinfo"_s);
            for (const auto& name : info.entryList(QDir::Files)) {
                QFile fd(info.filePath(name));
                if (fd.open(QIODevice::ReadOnly)) watches+=fd.readAll().count("inotify wd:");
            }
            qInfo("Initial scan: %zu entries, %lld ms, %lld us CPU, %ld KiB peak RSS, %d inotify watches",
                app.m_index->itemCount(),static_cast<long long>(ms),us,end.ru_maxrss,watches);
            VERIFY(app.m_settings.indexFolders==QStringList{QDir::homePath()});
            VERIFY(app.m_index->itemCount() >= (mode=="quota"?100:500000));
            if (mode=="quota") {
                VERIFY(app.m_index->watchLimitReached());
                app.showSettings();
                VERIFY(until([&]{return app.m_settingsEditor->indexScopeStatus().contains(u"inotify");}));
                waitMs(4300);
                const auto last=app.m_index->folderStatuses().front().lastVerified;
                waitMs(3500);
                VERIFY(last == app.m_index->folderStatuses().front().lastVerified);
            }
            return true;
        }
        if (mode == "instant" || mode == "indexing") {
            const bool building = mode == "indexing";
            if (building) VERIFY(until([&]{ return app.m_index->isRefreshing(); },8000));
            qInfo() << "Input starts at" << steadyMs() << "prewarm" << w->property("prewarmed");
            const auto sent = sendDouble();
            qInfo() << "Second release sent at" << sent;
            VERIFY(sent && until([&]{return visible() && app.m_launcherRevealedAt.has_value();}));
            const bool inProgress = app.property("tapDuringIndex").toBool();
            auto elapsed = *app.m_launcherRevealedAt - sent;
            qInfo() << "Second Ctrl release to exposed frame (ms)" << mode << elapsed << "indexing" << inProgress;
            VERIFY(elapsed <= 150);
            if (building) VERIFY(inProgress);
            return true;
        }
        if (mode == "latency") {
            VERIFY(until([&] { return w->property("prewarmed").toBool() && hidden(); }, 10000));
            VERIFY(hidden() && d.shortcuts.contains(1));
            for (int trial = 0; trial < 21; ++trial) {
                VERIFY(invoke(1) && until(visible));
                VERIFY(until([&]{return d.latency.size() == trial + 1;}));
                app.hideLauncher();
                waitMs(75);
            }
            const auto cold = d.latency.takeFirst();
            qInfo() << "Warm frames (ms)" << d.latency;
            std::sort(d.latency.begin(), d.latency.end());
            qInfo() << "Shortcut to exposed frame (ms): first" << cold << "p50" << d.latency[9] << "p95" << d.latency[18];
            VERIFY(cold <= 150 && d.latency[18] <= 100);
            return true;
        }
        if (mode == "mixed") {
            VERIFY(QGuiApplication::screens().size()==2);
            VERIFY(input(u"left"_s));
            waitMs(120);
            VERIFY(input(u"double"_s) && until(visible));
            qInfo() << "First output" << w->screen()->name() << w->size() << w->devicePixelRatio();
            VERIFY(w->screen()->name() == u"Virtual-0" && w->devicePixelRatio()==1);
            app.hideLauncher();
            waitMs(100);
            VERIFY(input(u"right"_s));
            waitMs(120);
            qInfo() << "Compositor output" << activeOutput()->name();
            VERIFY(input(u"double"_s) && until(visible));
            waitMs(200);
            qInfo() << "Second output" << w->screen()->name() << w->size() << w->devicePixelRatio();
            VERIFY(w->screen()->name() == u"Virtual-1" && w->devicePixelRatio()==1.5);
            auto* layer = LayerShellQt::Window::get(w);
            VERIFY(qAbs(layer->margins().left() - (w->screen()->availableSize().width()-w->width())/2) <= 1);
            VERIFY(w->grabWindow().save(work + u"/mixed.png"_s));
            launcher->setPinned(true);
            VERIFY(until([&]{ return app.m_trayMenus.contains(u"linuxshun.capture"_s); }));
            app.showTrayMenu();
            QAction* grab = nullptr;
            for (auto* action : d.menu->findChildren<QAction*>())
                if (action->text() == u"截当前屏幕") grab = action;
            VERIFY(grab && grab->isEnabled());
            grab->trigger();
            const auto picture = [&]() -> QString {
                for (auto& clip : app.m_clipStore->clips())
                    if (clip.screenshot && !app.m_clipStore->imagePending(clip.id)) return app.m_clipStore->imagePath(clip.id);
                return {};
            };
            VERIFY(until([&]{return !picture().isEmpty();}, 7500));
            const QImage full(picture());
            VERIFY(full.size() == QSize(1600,1050) && full.pixelColor(510,260).lightness() > 100);
            VERIFY(full.save(work + u"/active-output.png"_s));
            qInfo("Captured active second output without pointer motion");
            auto configure = [](QStringList options) {
                QProcess process;
                process.setProcessChannelMode(QProcess::ForwardedChannels);
                process.start(u"kscreen-doctor"_s, options);
                return process.waitForStarted() && until([&]{return process.state() == QProcess::NotRunning;}) && process.exitCode()==0;
            };
            VERIFY(configure({u"output.2.disable"_s}));
            waitMs(330);
            qInfo() << "After removal" << qApp->screens().size() << w->screen()->name() << w->devicePixelRatio() << w->isExposed() << w->property("outputName");
            VERIFY(until([&] { return w->isExposed() && qApp->screens().size()==1 && w->screen()->name()==u"Virtual-0" && w->devicePixelRatio()==1; }));
            VERIFY(configure({u"output.2.enable"_s, u"output.2.position.1600,0"_s, u"output.2.scale.1.5"_s}));
            VERIFY(until([] {return qApp->screens().size()==2;}));
            VERIFY(configure({u"output.1.scale.1.25"_s}));
            VERIFY(until([&] { return w->isExposed() && w->devicePixelRatio()==1.25; }));
            qInfo("Output removal, reconnect and live scale change passed");
            return true;
        }
        if (qgetenv("LINUXSHUN_APP_TEST") == "degraded" || qgetenv("LINUXSHUN_APP_TEST") == "disabled") {
            VERIFY(!app.m_clipStore->isOpen());
            VERIFY(until(visible));
            launcher->setQuery(u"linuxshunfixture"_s);
            VERIFY(until([&] { return launcher->results()->count() == 2; }));
            return true;
        }
        if (qgetenv("LINUXSHUN_APP_TEST") == "restart") {
            VERIFY(app.m_settings.terminal == u"kitty");
            VERIFY(app.m_clipStore->isOpen() && app.m_clipStore->clips().size() == 321);
            if (!w || !until(hidden) || app.m_settings.hotkey != u"Ctrl+Alt+F9" || app.m_settings.usageReport
                || app.m_settings.selectedDrives != QStringList{u"/media/Case"_s}) return false;
            QFile ready(work + u"/ready"_s);
            if (!ready.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
            QObject::connect(w, &QWindow::activeChanged, w, [w, work] {
                if (w->isActive() && !QFile(work + u"/awake"_s).open(QIODevice::WriteOnly | QIODevice::NewOnly))
                    qWarning("Cannot write activation marker");
            });
            qInfo("Restart restored settings and drives");
            return true;
        }
        VERIFY(until(visible));
        waitMs(260);
        VERIFY(!app.m_settings.usageReport);
        VERIFY(d.tray && d.menu && d.menu->actions().size() >= 12 && !qApp->windowIcon().isNull());
        VERIFY(w->activeFocusItem());
        auto image = w->grabWindow();
        qInfo() << "Launcher RHI" << w->rendererInterface()->graphicsApi() << w->size() << image.size() << w->devicePixelRatio();
        VERIFY(w->width() == 760 && w->height() > 70 && qFuzzyCompare(w->devicePixelRatio(), qEnvironmentVariable("EXPECTED_SCALE").toDouble()));
        VERIFY(until([] { return watcher && !watcher->service.isEmpty(); }));
        VERIFY(!image.isNull() && qAbs(image.width()-w->width()*w->devicePixelRatio()) <= 1);
        VERIFY(image.save(work + u"/launcher.png"_s));
        if (mode == "software" || mode == "fallback") {
            VERIFY(w->rendererInterface()->graphicsApi() == QSGRendererInterface::Software);
            return true;
        }
        VERIFY(w->rendererInterface()->graphicsApi() == QSGRendererInterface::OpenGL);
        if (qgetenv("LINUXSHUN_APP_TEST") == "scale") return true;
        TestFileManager files;
        auto bus = QDBusConnection::sessionBus();
        VERIFY(bus.registerObject(u"/org/freedesktop/FileManager1"_s, &files, QDBusConnection::ExportAllSlots));
        VERIFY(bus.registerService(u"org.freedesktop.FileManager1"_s));
        VERIFY(d.shortcuts.contains(4));
        VERIFY(input(u"move"_s) && until(hidden));
        qInfo("Double Ctrl with pointer motion passed");
        VERIFY(input(u"interrupt"_s));
        waitMs(480);
        VERIFY(hidden());
        VERIFY(input(u"hold"_s));
        waitMs(480);
        VERIFY(hidden());
        VERIFY(input(u"type"_s) && until(visible));
        VERIFY(until([&]{ return launcher->query() == u"z"; }));
        VERIFY(input(u"esc"_s) && until(hidden));
        qInfo("KWin routed moving double tap, Ctrl+U interruption, long press, first character and Escape");
        VERIFY(second({}) && until(visible));
        waitMs(300);
        VERIFY(second({u"--toggle"_s}) && until(hidden));
        VERIFY(second({u"--query"_s, u"linuxshunfixture"_s}) && until(visible));
        VERIFY(until([&]{return launcher->results()->count() == 2;}));
        VERIFY(launcher->results()->at(0)->target.contains(u"fixture"));
        key(w, Qt::Key_Down);
        VERIFY(until([&]{return launcher->currentRow() == 1;}));
        key(w, Qt::Key_Up);
        VERIFY(until([&]{return launcher->currentRow() == 0;}));
        const auto started = [&](int which) { return QFileInfo::exists(work + u"/started%1"_s.arg(which)); };
        const int first = launcher->results()->at(0)->target.contains(u"fixture1") ? 1 : 2;
        key(w, Qt::Key_Return);
        VERIFY(until([&]{return started(first);}) && until(hidden));
        app.showLauncher(u"linuxshunfixture"_s);
        VERIFY(until(visible) && until([&]{return launcher->results()->count()==2;}));
        const int index = launcher->results()->at(0)->target.contains(u"fixture%1"_s.arg(first)) ? 2 : 1;
        key(w, Qt::Key_0 + index, Qt::ControlModifier, QString::number(index));
        VERIFY(until([&]{return started(3-first);}) && until(hidden));
        app.showLauncher();
        VERIFY(until(visible));
        key(w, Qt::Key_Z,  {}, u"z"_s);
        VERIFY(until([&]{return launcher->query() == u"z";}));
        launcher->setQuery(u"linuxshunfixture"_s);
        VERIFY(until([&]{return launcher->results()->count() == 2;}));
        const auto target = launcher->results()->at(0)->target;
        key(w, Qt::Key_Return, Qt::ControlModifier);
        VERIFY(until([&]{return !files.items.isEmpty();}) && until(hidden));
        VERIFY(QUrl(files.items.first()).toLocalFile() == target);
        app.showLauncher(u"zisefeichuan"_s);
        VERIFY(until(visible) && until([&]{return launcher->results()->count() == 2;}));
        VERIFY(!desktopIcon(u"fixture1.desktop"_s).isEmpty());
        VERIFY(launcher->results()->at(0)->name.startsWith(u"紫色飞船"));
        VERIFY(w->grabWindow().save(work + u"/search.png"_s));
        const auto testFixture = launcher->results()->at(0)->path;
        const auto desktopPath = launcher->results()->at(0)->target;
        launcher->trigger(0, Launcher::CopyPath);
        VERIFY(qApp->clipboard()->text() == desktopPath);
        shell::copyFiles({desktopPath});
        VERIFY(qApp->clipboard()->mimeData() && qApp->clipboard()->mimeData()->urls() == QList<QUrl>{QUrl::fromLocalFile(desktopPath)});
        QFile owned(work + u"/fixture file.txt"_s);
        VERIFY(owned.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        VERIFY(owned.write("fixture") == 7);
        owned.close();
        const auto success = [&](auto action) {
            auto result = std::make_shared<std::atomic<int>>(0);
            action([result](bool ok) { *result = ok ? 1 : -1; });
            return until([&]{return *result != 0;}) && *result == 1;
        };
        VERIFY(success([&](auto done) { shell::open(owned.fileName(), false, done); }));
        VERIFY(until([&]{return QFileInfo::exists(work + u"/opened"_s);}));
        const auto terminalFolder = work + u"/a \\folder\n汉字"_s;
        VERIFY(QDir().mkpath(terminalFolder));
        VERIFY(success([&](auto done) { shell::openTerminalIn(u"kitty"_s, {}, terminalFolder, done); }));
        QFile terminal(work + u"/terminal"_s);
        VERIFY(until([&]{ return terminal.size()>0; }) && terminal.open(QIODevice::ReadOnly));
        VERIFY(terminal.readAll() == terminalFolder.toUtf8() + "|0");
        terminal.close();
        VERIFY(success([&](auto done) { shell::openTerminalIn(u"kitty"_s, {}, terminalFolder, done,true); }));
        VERIFY(until([&]{return QFileInfo::exists(work+u"/admin-terminal"_s);}));
        VERIFY(success([&](auto done) { shell::recycle({owned.fileName()}, nullptr, done); }));
        const auto raw = work.toUtf8() + "/mixed-\\#\n\xff.txt";
        const auto encoded = posix::text(raw.toStdString());
        QFile otherFile(encoded);
        VERIFY(otherFile.open(QIODevice::NewOnly|QIODevice::WriteOnly));
        otherFile.close();
        const int fd = ::open(raw.constData(), O_CREAT|O_EXCL|O_WRONLY, 0600);
        VERIFY(fd >= 0 && ::write(fd, "text", 4) == 4);
        ::close(fd);
        shell::copyFiles({encoded});
        VERIFY(qApp->clipboard()->mimeData()->urls().first().toEncoded().contains("%FF"));
        files.items.clear();
        shell::reveal(encoded);
        VERIFY(until([&]{return !files.items.empty() && files.items.first().contains(u"%FF");}));
        VERIFY(success([&](auto done) { shell::open(encoded, false, done); }));
        VERIFY(until([&]{
            QFile opened(work + u"/opened"_s);
            return opened.open(QIODevice::ReadOnly) && opened.readAll() == raw;
        }));
        VERIFY(success([&](auto done) { shell::rename(encoded, u"renamed-\ue000ff.txt"_s, nullptr, done); }));
        VERIFY(::access(raw.constData(), F_OK) < 0 && otherFile.exists());
        const auto renamed = work + u"/renamed-\ue000ff.txt"_s;
        VERIFY(success([&](auto done) { shell::recycle({renamed}, nullptr, done); }));
        VERIFY(::access(posix::native(renamed), F_OK) < 0 && otherFile.exists());
        VERIFY(!owned.exists() && QFileInfo::exists(work + u"/home/.local/share/Trash/files/fixture file.txt"_s));
        VERIFY(w->isVisible());
        const auto peer = work + u"/peer"_s;
        VERIFY(QDir().mkpath(peer + u"/linuxshun"_s));
        {
            QSettings prefs(peer + u"/linuxshun/linuxshun.ini"_s, QSettings::IniFormat);
            prefs.setValue(u"Launcher/DoubleCtrl"_s, false);
            prefs.setValue(u"Launcher/ExplorerMenu"_s, false);
            prefs.setValue(u"Launcher/UriProtocol"_s, false);
            prefs.setValue(u"Update/Automatic"_s, false);
        }
        QProcess other;
        auto env = QProcessEnvironment::systemEnvironment();
        env.remove(u"LINUXSHUN_APP_TEST"_s);
        other.setProcessEnvironment(env);
        other.start(QCoreApplication::applicationFilePath(), {u"--profile"_s, peer});
        VERIFY(other.waitForStarted() && until(hidden, 15000)); // 另一个实例冷启动，高负载时要好几秒
        VERIFY(second({u"--quit"_s}, peer));
        VERIFY(until([&]{return other.state() == QProcess::NotRunning;}) && other.exitCode() == 0);
        app.showSettings();
        auto* settings = app.m_settingsWindow.data();
        auto* editor = app.m_settingsEditor.data();
        VERIFY(settings && settings->isVisible() && editor);
        VERIFY(QMetaObject::invokeMethod(settings, "loadAllPages"));
        for (int i = 0; i < 13; ++i) {
            VERIFY(QMetaObject::invokeMethod(settings, "showPage", Q_ARG(QVariant, i), Q_ARG(QVariant, 0)));
            waitMs(55);
            VERIFY(settings->property("currentPage").toInt() == i);
        }
        auto* stats = settings->findChild<QObject*>(u"linuxStatistics"_s);
        VERIFY(stats && !stats->property("checked").toBool() && !stats->property("enabled").toBool());
        VERIFY(settings->property("allPagesLoaded").toBool());
        VERIFY(QMetaObject::invokeMethod(settings, "showPage", Q_ARG(QVariant, 0), Q_ARG(QVariant, 0)));
        waitMs(200);
        VERIFY(settings->grabWindow().save(work + u"/settings.png"_s));
        for (auto language : {u"en"_s, u"ru"_s, u"zh"_s}) {
            editor->setLanguage(language);
            waitMs(90);
            auto notice = QCoreApplication::translate("SettingsWindow", "Linux 版暂不发送统计。");
            VERIFY(language == u"zh" ? notice.startsWith(u"Linux") : notice.contains(u"Linux") && !notice.contains(u"统计"));
        }
        editor->setTerminal(u"kitty"_s);
        const auto savedPath = qgetenv("PATH");
        qputenv("PATH", work.toUtf8() + "/empty");
        VERIFY(!editor->terminals().isEmpty());
        qputenv("PATH", savedPath);
        const auto fixture = testFixture;
        emit launcher->appNameRequested(fixture, u"AliasSample"_s);
        auto present = [&]() {
            auto apps = app.m_apps->apps();
            return std::ranges::any_of(*apps, [&](const auto& entry) {return entry.name == u"AliasSample";});
        };
        VERIFY(until(present));
        editor->userApps()->setHidden(fixture, true);
        VERIFY(until([&]{return !present();}));
        editor->userApps()->setHidden(fixture, false);
        VERIFY(until(present));
        {
            const auto blocked = work + u"/blocked-favorites"_s;
            QFile blocker(blocked);
            VERIFY(blocker.open(QFile::WriteOnly|QFile::NewOnly));
            blocker.close();
            Favorites book(blocked + u"/favorites.json"_s);
            FavoritesSettings picker(editor);
            picker.setCatalogs(app.m_apps.get(), app.m_places.get());
            picker.setStore(&book);
            VERIFY(!picker.toggleApp(fixture));
            VERIFY(picker.message().contains(u"未能保存") && book.contains(fixture));
            VERIFY(blocker.remove() && QDir().mkpath(blocked));
            VERIFY(until([&]{return QFileInfo::exists(blocked + u"/favorites.json"_s);}, 6000));
            Favorites disk(blocked + u"/favorites.json"_s);
            disk.load();
            VERIFY(disk.contains(fixture));
        }
        const auto favoritesCount = app.m_favorites->items().size();
        VERIFY(app.m_favorites->add({.kind=Favorite::Kind::App, .path=fixture, .name=u"Fixture"_s}));
        VERIFY(editor->favorites()->setHotkey(favoritesCount, u"Ctrl+Alt+F6"_s).isEmpty());
        VERIFY(d.shortcuts.contains(100));
        VERIFY(!KGlobalAccel::self()->globalShortcut(instanceId(), u"open100"_s).isEmpty());
        VERIFY(editor->favorites()->setHotkey(favoritesCount, {}).isEmpty());
        VERIFY(!d.shortcuts.contains(100));
        app.m_favorites->remove(fixture);
        const auto custom = work + u"/scope-folder"_s;
        VERIFY(QDir().mkpath(custom));
        emit launcher->folderSettingsRequested();
        VERIFY(settings->property("currentPage") == settings->property("scopePage"));
        emit launcher->folderAddRequested(custom);
        VERIFY(app.m_settings.indexFolders.contains(custom));
        emit launcher->excludeFolderRequested(custom, {});
        VERIFY(app.m_settings.excludedPaths.contains(custom));
        emit launcher->restoreFolderRequested(custom);
        VERIFY(!app.m_settings.excludedPaths.contains(custom));
        auto syncFolder = work + u"/sync-test"_s;
        VERIFY(QDir().mkpath(syncFolder));
        Settings sync = app.m_settings;
        sync.backupFolder = syncFolder;
        sync.settingsSync = false;
        sync.settingsSyncFavorites = true;
        sync.save();
        app.settingsEdited(sync);
        editor->setSettings(sync);
        editor->setSettingsSync(true);
        VERIFY(ini::flush(Settings::filePath(), std::chrono::seconds(4)));
        bool completed = false;
        app.m_sync->syncNow([&]{completed=true;});
        VERIFY(until([&]{return completed;}));
        VERIFY(app.m_sync->state().value(u"on"_s).toBool());
        VERIFY(!QDir(syncFolder).entryList({u"LinuxShun-sync-*.json"_s}, QDir::Files).isEmpty());
        editor->setSettingsSync(false);
        editor->stopBackups();
        const auto clipZip = work + u"/history.zip"_s;
        emit editor->clipboardBackupRequested(clipZip);
        VERIFY(until([&]{return QFileInfo::exists(clipZip);}));
        VERIFY(until([&]{return !editor->clipboardBackupBusy();}));
        editor->setOpenMode(u"panel"_s);
        app.showLauncher();
        VERIFY(until([&]{ return visible() && launcher->panel() && app.m_launcherRevealedAt.has_value(); }));
        app.hideLauncher();
        VERIFY(until([&]{return hidden() && !w->isActive();}));
        editor->setOpenMode(u"fullscreen"_s);
        app.showLauncher();
        VERIFY(until(visible) && launcher->panel() && w->size() == w->screen()->availableSize());
        app.hideLauncher();
        editor->setOpenMode(u"box"_s);
        editor->setAutostart(true);
        VERIFY(editor->autostart());
        QFile startup(work + u"/home/.config/autostart/"_s + instanceId() + u".desktop"_s);
        VERIFY(startup.open(QIODevice::ReadOnly) && startup.readAll().contains(Settings::profile().toUtf8()));
        editor->setAutostart(false);
        VERIFY(!editor->autostart());
        auto* layer = LayerShellQt::Window::get(w);
        VERIFY(layer->margins().left() == (w->screen()->availableSize().width()-760)/2);
        VERIFY(layer->margins().top() == qRound(0.2 * w->screen()->availableSize().height()));
        editor->setRecordingHotkey(true);
        VERIFY(d.shortcuts.isEmpty());
        editor->setRecordingHotkey(false);
        VERIFY(d.shortcuts.contains(4));
        editor->setDoubleCtrl(false);
        VERIFY(!d.shortcuts.contains(4));
        editor->setDoubleCtrl(true);
        VERIFY(d.shortcuts.contains(4));
        QAction taken;
        taken.setObjectName(u"busy"_s);
        taken.setText(u"Busy"_s);
        taken.setProperty("componentName", u"fixture"_s);
        VERIFY(KGlobalAccel::self()->setShortcut(&taken, {QKeySequence(u"Ctrl+Alt+F8"_s)}, KGlobalAccel::NoAutoloading));
        editor->setHotkey(u"Ctrl+Alt+F8"_s);
        // 冲突时说出占用者。
        VERIFY(editor->hotkeyError().contains(u"Busy"_s));
        KGlobalAccel::self()->removeAllShortcuts(&taken);
        // 录制框能交出的单个功能键和带 Meta 的组合，注册后按下都会触发。
        {
            QList<std::pair<QString,QByteArray>> keys;
            const int codes[]={KEY_F1,KEY_F2,KEY_F3,KEY_F4,KEY_F5,KEY_F6,KEY_F7,KEY_F8,KEY_F9,KEY_F10,KEY_F11,KEY_F12};
            for (int i=0;i<12;++i) keys.append({u"F%1"_s.arg(i+1),"keys:"+QByteArray::number(codes[i])});
            keys.append({u"Win+Alt+F9"_s,"keys:125,56,67"});
            for (const auto& [key,press] : keys) {
                int fired=0;
                VERIFY(d.bind(90,key,[&]{++fired;}));
                VERIFY(input(QString::fromLatin1(press)));
                if (!until([&]{return fired==1;})) {
                    qCritical()<<"Shortcut did not fire"<<key;
                    VERIFY(false && "recorded shortcut fires");
                }
                d.unbind(90);
            }
        }
        editor->setHotkey(u"Ctrl+Alt+F9"_s);
        VERIFY(d.shortcuts.contains(1) && editor->hotkeyError().isEmpty());
        QAction foreign;
        foreign.setObjectName(u"other"_s);
        foreign.setText(u"Other"_s);
        foreign.setProperty("componentName", u"foreign"_s);
        VERIFY(KGlobalAccel::self()->setShortcut(&foreign, {QKeySequence(u"Ctrl+Alt+F7"_s)}, KGlobalAccel::NoAutoloading));
        editor->setRecordingHotkey(true);
        editor->setHotkey(u"Ctrl+Alt+F7"_s);
        editor->setRecordingHotkey(false);
        VERIFY(editor->hotkey() == u"Ctrl+Alt+F9" && !editor->hotkeyError().isEmpty());
        VERIFY(KGlobalAccel::self()->shortcut(&foreign) == QList<QKeySequence>{QKeySequence(u"Ctrl+Alt+F7"_s)});
        KGlobalAccel::self()->removeAllShortcuts(&foreign);
        VERIFY(invoke(1) && until(visible));
        waitMs(250);
        VERIFY(invoke(1) && until(hidden));
        // 搜索框还在取焦时打开设置，设置要拿到焦点并留住。固定的搜索框仍显示，未固定的照常收起。
        for (const bool pinned : {true,false}) for (const int gap : {0,15,40,80,140}) {
            settings->hide();
            launcher->setPinned(pinned);
            app.showLauncher();
            if (gap) waitMs(gap);
            app.showSettings();
            const bool taken=until([&]{return settings->isActive();});
            waitMs(350);
            if (!taken || !settings->isActive() || w->isVisible()!=pinned) {
                qCritical()<<"Settings focus"<<pinned<<gap<<taken<<settings->isActive()<<w->isVisible();
                VERIFY(false && "settings keep the focus");
            }
            launcher->setPinned(false);
            app.hideLauncher();
        }
        editor->setAllDrives(false);
        for (auto row : editor->drives())
            editor->setDriveSelected(row.toMap().value(u"root"_s).toString(), false);
        editor->setDriveSelected(u"/media/Case"_s, true);
        VERIFY(ini::flush(Settings::filePath(), std::chrono::seconds(4)));
        QLockFile locked(Settings::filePath() + u".lock"_s);
        VERIFY(locked.tryLock());
        QElapsedTimer responsiveness;
        responsiveness.start();
        editor->setHotkey(u"Ctrl+Alt+F10"_s);
        VERIFY(responsiveness.elapsed() < 700);
        VERIFY(until([&]{ return !settings->property("linuxWriteError").toString().isEmpty(); }, 4000));
        VERIFY(until([] { return watcher->findChild<TestNotifications*>()->count > 0; }));
        locked.unlock();
        editor->setHotkey(u"Ctrl+Alt+F9"_s);
        VERIFY(ini::flush(Settings::filePath(), std::chrono::seconds(3)));
        VERIFY(until([&]{ return settings->property("linuxWriteError").toString().isEmpty(); }));
        VERIFY(Settings::indexFolderPath(work + u"/%HOME%"_s) == (work + u"/%HOME%"_s).toStdWString());
        d.menu->defaultAction()->trigger();
        VERIFY(until(visible));
        app.setPanel(true);
        VERIFY(launcher->panel());
        waitMs(100);
        app.setPanel(false);
        VERIFY(!launcher->panel());
        app.hideLauncher();
        app.showClipboard();
        VERIFY(until([&] {return app.m_clipWindow && app.m_clipWindow->isExposed() && app.m_clipRevealedAt && app.m_clipWindow->isActive();}));
        waitMs(kSeenBeforeMs);
        app.toggleClipboard(steadyMs());
        VERIFY(!app.m_clipWindow->isVisible());
        // 搜索框开着时贴在它下面，之后仍回到记住的位置。
        const auto offset = [](QWindow* window) { return desktop::get<desktop::Overlays>().offset(window); };
        const auto remembered = offset(app.m_clipWindow);
        d.menu->defaultAction()->trigger();
        VERIFY(until([&] { return visible() && app.focusedField(); }));
        app.showClipboard();
        VERIFY(until([&] { return app.m_clipWindow->isExposed(); }));
        VERIFY(offset(app.m_clipWindow).x() >= offset(app.m_window).x() && offset(app.m_clipWindow).y() > offset(app.m_window).y());
        app.hideClipboard();
        app.hideLauncher();
        app.showClipboard();
        VERIFY(until([&] { return app.m_clipWindow->isExposed(); }));
        VERIFY(offset(app.m_clipWindow) == remembered);
        app.hideClipboard();
        VERIFY(app.m_clipStore->isOpen());
        const auto now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < 321; ++i)
            VERIFY(app.m_clipStore->add({.text=u"private %1"_s.arg(i)}, now - 40LL * 86400000 + i) > 0);
        app.m_clipStore->flush();
        qInfo("Desktop session passed");
        return true;
#undef VERIFY
    }
};
void launchTest(App* app)
{
    if (!isolatedTest() || !qEnvironmentVariableIsSet("LINUXSHUN_APP_TEST")) return;
    if (qgetenv("LINUXSHUN_APP_TEST") == "legacy" && Settings::profile() == qEnvironmentVariable("WORK") + u"/legacy"_s) {
        QFile marker(qEnvironmentVariable("WORK") + u"/legacy-ready"_s);
        if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly)) qFatal("Cannot signal legacy instance");
        return;
    }
    if (qgetenv("LINUXSHUN_APP_TEST")=="integration") return DesktopTest::watchIntegration(app);
    if (!testProfile()) return;
    QTimer::singleShot(0, app, [app] {
        if (!DesktopTest::run(*app) || (qgetenv("LINUXSHUN_APP_TEST").startsWith("installed")
            && !DesktopTest::checkLauncher(*app))) QCoreApplication::exit(1);
        else if (qgetenv("LINUXSHUN_APP_TEST")=="clipboard-service" || qgetenv("LINUXSHUN_APP_TEST")=="clipboard-quit") return;
        else if (qgetenv("LINUXSHUN_APP_TEST") != "restart" && qgetenv("LINUXSHUN_APP_TEST") != "crash" && qgetenv("LINUXSHUN_APP_TEST") != "installed" && qgetenv("LINUXSHUN_APP_TEST") != "installed-clip") QCoreApplication::exit(0);
    });
}
}
#include "DesktopTest.moc"
