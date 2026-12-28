#include "LinuxStartup.h"
#include "clipboard/WinV.h"
#include "Desktop.h"
#include "DesktopHints.h"
#include "desktop/ModifierKeys.h"
#include "desktop/Select.h"
#include "desktop/Hotkeys.h"
#include "../brand/Logo.h"
#include "../integration/ServiceMenus.h"
#include "BundledPlugins.h"
#include "FilePreview.h"
#include "QmlRuntime.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QStandardPaths>
#include <QProcess>
#include <QStyleHints>
#include <sys/socket.h>
#include <QSocketNotifier>
#include <QSessionManager>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
QString component;
QLocalServer* listener;
QString backend;
volatile sig_atomic_t terminationFd = -1;

extern "C" void terminateSession(int)
{
    const int saved = errno;
    const char code = 1;
    if (terminationFd >= 0) {
        const auto sent = ::write(terminationFd,&code,1);
        (void)sent;
    }
    errno = saved;
}

void watchTermination(std::function<bool()> prepare)
{
    int channel[2];
    if (::pipe2(channel,O_CLOEXEC | O_NONBLOCK)) {
        qWarning("Cannot monitor termination (errno %d)", errno);
        return;
    }
    terminationFd=channel[1];
    struct sigaction action{};
    action.sa_handler=terminateSession;
    sigemptyset(&action.sa_mask);
    action.sa_flags=SA_RESTART;
    ::sigaction(SIGTERM,&action,nullptr);
    ::sigaction(SIGINT,&action,nullptr);
    auto* incoming=new QSocketNotifier(channel[0],QSocketNotifier::Read,qApp);
    QObject::connect(incoming,&QSocketNotifier::activated,qApp,[incoming,prepare] {
        incoming->setEnabled(false);
        if (!prepare()) qWarning("Meta+V restoration pending at termination");
        QCoreApplication::quit();
    });
    QObject::connect(qApp,&QGuiApplication::commitDataRequest,qApp,[prepare](QSessionManager& manager) {
        if (!prepare()) qWarning("Meta+V restoration pending at logout");
        manager.setRestartHint(QSessionManager::RestartNever);
        QCoreApplication::quit();
    },Qt::DirectConnection);
}
}

QString instanceId() { return component; }
QString statePath() { return Settings::dataDir() + u"/state.ini"_s; }
QString rendererName() { return backend; }
std::uint64_t steadyMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool isolatedTest()
{
    return qgetenv("LINUXSHUN_NESTED") == "1" && qgetenv("WAYLAND_DISPLAY") == "wayland-nested"
        && qgetenv("XDG_RUNTIME_DIR") == qgetenv("WORK") + "/run" && qgetenv("QT_QPA_PLATFORM") == "wayland";
}
bool previewRequested(int argc, char** argv)
{
    if (argc < 2 || !QByteArrayView(argv[1]).startsWith("--preview-")) return false;
    qputenv("LINUXSHUN_PREVIEW", "1");
    return true;
}

void prepareGraphics(int, char**)
{
    qmlruntime::prepare();
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
    qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qunsetenv("QT_WAYLAND_RECONNECT");
}

static void selectRenderer()
{
    const bool software = Settings::storedRenderer() == u"software" || qgetenv("QT_QUICK_BACKEND") == "software";
    QOpenGLContext gl;
    QOffscreenSurface surface;
    if (!software && gl.create()) {
        surface.setFormat(gl.format());
        surface.create();
        if (surface.isValid() && gl.makeCurrent(&surface)) {
            gl.doneCurrent();
            QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
            backend = u"opengl"_s;
            return;
        }
    }
    if (!software) qWarning("OpenGL context unavailable, falling back to software");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    backend = u"software"_s;
}

std::optional<int> Instance::acquire(QString profile, bool quit, bool toggle, bool settings,
                                    const QString& at, const QString& query, bool background, bool capture)
{
    if (!profile.isEmpty()) {
        if (!QDir().mkpath(profile)) { qCritical("Cannot create profile"); return 2; }
        const auto fixed = QFileInfo(profile).canonicalFilePath();
        if (fixed.isEmpty()) return 2;
        Settings::useProfile(fixed);
    } else {
        const auto config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
        if (!QDir().mkpath(config)) return 2;
        const auto fixed = QFileInfo(config).canonicalFilePath();
        if (fixed.isEmpty()) return 2;
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, fixed);
    }
    const auto dir = QFileInfo(Settings::filePath()).absolutePath();
    if (!QDir().mkpath(dir) || !ws::profile::ownedDirectory(dir) || !ws::profile::safeFile(Settings::filePath())) {
        qCritical("Unsafe settings file or internal directory. Check ownership and remove internal symlinks.");
        return 2;
    }
    if (!QDir().mkpath(Settings::dataDir())) { qCritical("Cannot create data directory"); return 2; }
    if (!ws::profile::ownedDirectory(Settings::dataDir())) {
        qCritical("Unsafe data directory");
        return 2;
    }
    const auto hash = QCryptographicHash::hash(Settings::filePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    component = u"linuxshun_"_s + QString::fromLatin1(hash);
    const auto name = u"linuxshun-%1-%2"_s.arg(getuid()).arg(QString::fromLatin1(hash));
    lock = std::make_unique<QLockFile>(Settings::dataDir() + u"/instance.lock"_s);
    lock->setStaleLockTime(0);
    if (!lock->tryLock()) {
        if (lock->error() != QLockFile::LockFailedError) { qCritical("Profile lock failed"); return 2; }
        QLocalSocket socket;
        socket.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
        QDeadlineTimer deadline(3000);
        do {
            socket.connectToServer(name);
            if (socket.waitForConnected(100)) break;
            socket.abort();
            QThread::msleep(25);
        } while (!deadline.hasExpired());
        if (socket.state() != QLocalSocket::ConnectedState) { qCritical("Cannot reach running instance"); return 3; }
        ucred peer {};
        socklen_t length = sizeof(peer);
        if (getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &length) || peer.uid != getuid()) {
            qCritical("Cannot verify instance owner");
            return 3;
        }
        const auto action=qApp->property("desktopCommand").toString();
        const QString command = quit ? u"quit"_s : !action.isEmpty()?action : capture ? u"capture"_s : settings ? u"settings:"_s + at : toggle ? u"toggle"_s
            : !query.isEmpty() ? u"query:"_s + query : background ? u"background"_s : u"show"_s;
        // 启动器（系统自定义快捷键等）给的激活令牌交给主实例，否则合成器不让它拿键盘。
        const auto token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
        const auto sent = token.isEmpty() || token.contains(u' ') ? command : u"token:"_s + token + u' ' + command;
        socket.write(sent.toUtf8().toBase64() + '\n');
        return socket.waitForReadyRead(5000) && socket.readAll() == "OK" ? 0 : 3;
    }
    if (quit) return winv::giveBack(nullptr) ? 0 : 3;
    if (capture) {
        const auto root = Settings::dataDir() + u"/plugins"_s;
        const auto path = root + u"/linuxshun.capture.data"_s;
        if (QFileInfo(root).isSymLink() || QFileInfo(path).isSymLink() || !QDir().mkpath(path)
            || !ws::profile::ownedDirectory(path) || !ws::profile::safeFile(path + u"/capture.ini"_s)) {
            qCritical("Cannot open the capture profile");
            return 2;
        }
        QProcess tool;
        const auto bin=QCoreApplication::applicationDirPath();
        const auto program=plugin::bundled::program(QDir::cleanPath(bin+u"/../share/linuxshun/plugins/linuxshun.capture"_s),
            u"linuxshun.capture"_s,u"LinuxShunCapture"_s);
        if (program.isEmpty()) { qCritical("Missing capture program"); return 2; }
        tool.setProgram(program);
        tool.setArguments({u"--capture"_s});
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"WS_DATA_DIR"_s,path);
        tool.setProcessEnvironment(env);
        return tool.startDetached()?0:3;
    }

    if (QGuiApplication::platformName() == u"wayland") {
        auto args=QStringList{u"--watch-compositor"_s,component};
        if (!Settings::profile().isEmpty()) args << Settings::profile();
        watcher=new QProcess(qApp);
        watcher->setProcessChannelMode(QProcess::ForwardedChannels);
        watcher->start(QCoreApplication::applicationFilePath(),args);
    }
    server.setSocketOptions(QLocalServer::AbstractNamespaceOption);
    if (!server.listen(name)) { qCritical() << "IPC listen:" << server.errorString(); return 3; }
    listener = &server;
    QGuiApplication::setDesktopFileName(u"org.linuxshun.LinuxShun"_s);
    Backup::applyRestored();
    extern void startTestTray();
    startTestTray();
    selectRenderer();
    return std::nullopt;
}
void Instance::release()
{
    if (watcher && watcher->state()!=QProcess::NotRunning) {
        watcher->write("stop");
        watcher->closeWriteChannel();
        watcher->waitForFinished(500);
    }
    server.close();
    listener = nullptr;
    lock.reset();
    if (qApp->property("restart").isValid())
        QProcess::startDetached(QCoreApplication::applicationFilePath(), qApp->property("restart").toStringList());
}
void installSession(App* app)
{
    // 手势插件转交给主程序时要带上同一个配置目录。
    if (!Settings::profile().isEmpty()) qputenv("LINUXSHUN_PROFILE_DIR", QFile::encodeName(Settings::profile()));
    const auto action=qApp->property("desktopCommand").toString();
    if (!action.isEmpty()) QTimer::singleShot(0,app,[app,action]{app->handleCommand(action);});
    auto prepare=[app]{
        if (app->prepareToQuit()) return true;
        app->m_desktop->stopping=true;
        return false;
    };
    watchTermination(prepare);
    // 不能双击呼出的桌面，首次启动说明别的办法。隔离测试里不弹。
    const auto guide = Settings::dataDir() + u"/shortcut-guide"_s;
    if (!desktop::get<desktop::ModifierKeys>().support() && !qEnvironmentVariableIsSet("LINUXSHUN_NESTED")
        && !QFileInfo::exists(guide)) {
        QTimer::singleShot(1500, app, [app, guide] {
            QFile marker(guide);
            if (!marker.open(QIODevice::WriteOnly)) return;
            const auto suggested = u"Alt+Shift+Space"_s;
            std::function<void()> bind;
            if (!qstrcmp(desktop::get<desktop::Hotkeys>().name(), "portal") && app->m_settings.hotkey.isEmpty())
                bind = [app, suggested] {
                    app->m_settings.hotkey = suggested;
                    app->m_settings.save();
                    app->applyHotkey();
                    if (app->m_settingsEditor) app->m_settingsEditor->setSettings(app->m_settings);
                };
            DesktopHints::instance()->showShortcutGuide(suggested, std::move(bind));
        });
    }
    QObject::connect(qApp,&QCoreApplication::aboutToQuit,app,[prepare]{if (!prepare()) qWarning("Meta+V restoration pending at shutdown");},Qt::DirectConnection);
    QObject::connect(listener, &QLocalServer::newConnection, app, [app] {
        while (auto* socket = listener->nextPendingConnection()) {
            ucred peer {};
            socklen_t len = sizeof(peer);
            if (getsockopt(socket->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != getuid()) {
                socket->deleteLater();
                continue;
            }
            socket->setReadBufferSize(65536);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(6000, socket, &QObject::deleteLater);
            QObject::connect(socket, &QLocalSocket::readyRead, app, [socket, app] {
                if (!socket->canReadLine()) return;
                auto cmd = QString::fromUtf8(QByteArray::fromBase64(socket->readLine()));
                if (cmd.startsWith(u"token:")) {
                    const auto space = cmd.indexOf(u' ');
                    qputenv("XDG_ACTIVATION_TOKEN", cmd.mid(6, space - 6).toUtf8());
                    cmd = cmd.mid(space + 1);
                }
                if (cmd==u"quit") {
                    if (!app->prepareToQuit()) {
                        qWarning("Meta+V still pending, refusing quit");
                        socket->write("PENDING");
                        socket->disconnectFromServer();
                        return;
                    }
                }
                socket->write("OK");
                socket->flush();
                socket->disconnectFromServer();
                app->handleCommand(cmd);
            });
        }
    });
}
void setWindowIcon()
{
    QIcon::setFallbackThemeName(u"breeze"_s);
    const auto paint = [] {
        // 传图标名让桌面自己加载；传像素时部分桌面会在半透明边缘画出杂色。没安装时才用内置图。
        QGuiApplication::setWindowIcon(QIcon::fromTheme(QGuiApplication::desktopFileName(),
            brand::logo(qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark)));
    };
    QObject::connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, qApp, paint);
    paint();
    WindowFrame::setIcon(u"qrc:/branding/logo.png"_s);
}
#include "DesktopCommands.inc"
void App::handleCommand(const QString& cmd)
{
    if (cmd.startsWith(u"desktop:")) runDesktopCommand(cmd.mid(8));
    else if (cmd == u"quit") QCoreApplication::quit();
    else if (cmd == u"capture") {
        if (!m_pluginHost || !screenshotPluginOn() ||
            !m_pluginHost->notify(u"linuxshun.capture"_s,u"menu"_s,{{u"id"_s,u"capture"_s}},true))
            showDesktopError(tr("截图插件未启用或仍在启动，请检查插件设置后重试。"));
    }
    else if (cmd == u"toggle") toggleLauncher();
    else if (cmd == u"show") showLauncher();
    else if (cmd.startsWith(u"query:")) showLauncher(cmd.mid(6));
    else if (cmd.startsWith(u"settings:")) showSettings([place = cmd.mid(9)](QQuickWindow* w) {
        if (!place.isEmpty()) QMetaObject::invokeMethod(w, "showPlace", Q_ARG(QVariant, place));
    });
}
}
