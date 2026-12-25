#include "Platform.h"
#include "../plugins/Proxy.h"
#include "Capture.h"
#include "RecordingWorker.h"
#include "CaptureOcr.h"
#include "WaylandOverlay.h"
#include "Clipboard.h"
#include "Jobs.h"
#include "Protocol.h"
#include "WindowFrame.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QStandardPaths>
#include <csignal>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace ws::captureplugin {
std::optional<int> DesktopRuntime::prepare(int& argc, char** argv)
{
    std::signal(SIGPIPE, SIG_IGN);
    ::umask(0077);
    for (int i = 1; i < argc; ++i)
        args.append(QString::fromUtf8(argv[i]));
    if (args.contains(u"--recording-worker"_s)) {
        QGuiApplication worker(argc, argv);
        return capture::recording::recordingWorkerMain();
    }
    if (args.value(0) == u"--clipboard-owner" && args.size() == 2) {
        QCoreApplication worker(argc, argv);
        worker.setApplicationName(u"LinuxShunCapture"_s);
        return capture::serveClipboard(args[1]);
    }
    struct stat st{};
    local = !args.contains(u"--plugin"_s) && !(args.isEmpty() && !fstat(0, &st) && S_ISFIFO(st.st_mode));
    if (args.contains(u"--help"_s)) {
        qInfo("Usage: LinuxShunCapture [--capture | --ocr | --table | --translate | --translate-selection | --record | --present | --long | --pin [image] | --fullscreen [output] | --window [output] | --copy-file | --settings | --delay | --restore | --restore-draft | --show-pins | --close-pins | --quit | --plugin]");
        return 0;
    }
    if (local && args.size() > 1)
        args[1] = QFileInfo(args[1]).absoluteFilePath();
    return {};
}

std::optional<QJsonObject> DesktopRuntime::initialize() const
{
    return QJsonObject{{u"method"_s, u"initialize"_s}};
}

QString DesktopRuntime::profile(const QJsonObject& params)
{
    const auto path = params.value(u"dataDir"_s).toString(qEnvironmentVariable("WS_DATA_DIR"));
    const QDir data(path.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : path);
    if (!data.mkpath(u"."_s))
        return {};
    ws::network::settingsPath(data.canonicalPath());
    return data.canonicalPath();
}

static bool sameProgram(QLocalSocket& socket)
{
    ucred peer{};
    socklen_t size = sizeof peer;
    return !getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &size)
        && peer.uid == geteuid() && QFileInfo(u"/proc/%1/exe"_s.arg(peer.pid)).canonicalFilePath()
            == QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
}

std::optional<int> DesktopRuntime::claim(const QString& folder)
{
    if (folder.isEmpty() || QFileInfo(folder).ownerId() != geteuid()) {
        qCritical("Cannot access capture profile");
        return 2;
    }
    const auto id = QCryptographicHash::hash(folder.toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto address = u"linuxshun.capture.%1."_s.arg(geteuid()) + QString::fromLatin1(id);
    lock = std::make_unique<QLockFile>(QDir(folder).filePath(u".capture.lock"_s));
    lock->setStaleLockTime(0);
    if (!lock->tryLock()) {
        if (!local) {
            qCritical("Capture profile already in use");
            return 3;
        }
        QDeadlineTimer until(3000);
        do {
            QLocalSocket channel;
            channel.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
            channel.connectToServer(address);
            if (channel.waitForConnected(150) && sameProgram(channel)) {
                channel.write(QJsonDocument(QJsonArray::fromStringList(args)).toJson(QJsonDocument::Compact) + '\n');
                channel.flush();
                if (channel.waitForReadyRead(3000) && channel.readAll() == "OK")
                    return 0;
                break;
            }
            QThread::msleep(30);
        } while (!until.hasExpired());
        qCritical("Could not deliver command to capture instance");
        return 3;
    }
    server = std::make_unique<QLocalServer>();
    server->setSocketOptions(QLocalServer::AbstractNamespaceOption);
    if (!server->listen(address)) {
        qCritical("Cannot listen on the capture command socket");
        return 3;
    }
    qApp->setProperty("standaloneCapture", local);
    return {};
}

bool CaptureApp::idle() const
{
    return !QApplication::activeModalWidget() && !capture::pendingJobs && !m_historyLoading && !m_pinPending && m_pinTicket == m_pinTurn
        && (!m_capture || (!m_capture->busy() && !m_capture->platform->freezing))
        && !presenterOpen() && (!m_capture || !m_capture->recordingPanel()) && !panelBusy() && (!m_editor || !m_editor->isOpen()) && (!m_pins || !m_pins->count())
        && (!m_groupPromptWindow || !m_groupPromptWindow->isVisible())
        && (!m_settingsWindow || !m_settingsWindow->isVisible());
}

void DesktopRuntime::attach(CaptureApp& app)
{
    app.standalone = local;
    connect(server.get(), &QLocalServer::newConnection, &app, [this, &app] {
        while (auto* socket = server->nextPendingConnection()) {
            if (!sameProgram(*socket)) {
                socket->deleteLater();
                continue;
            }
            socket->setReadBufferSize(65536);
            QTimer::singleShot(3000, socket, &QObject::deleteLater);
            auto receive = [socket, &app] {
                if (!socket->canReadLine() || socket->property("accepted").toBool())
                    return;
                socket->setProperty("accepted", true);
                const auto message = QJsonDocument::fromJson(socket->readLine());
                if (!message.isArray())
                    return;
                const auto args = message.array().toVariantList();
                QStringList command;
                for (const auto& arg : args)
                    command.append(arg.toString());
                socket->write("OK");
                socket->flush();
                socket->disconnectFromServer();
                QTimer::singleShot(0, &app, [&app, command] { app.localCommand(command); });
            };
            connect(socket, &QLocalSocket::readyRead, &app, receive);
            receive();
        }
    });
    if (local) {
        QTimer::singleShot(0, &app, [this, &app] { app.localCommand(args); });
        auto* timer = new QTimer(&app);
        connect(timer, &QTimer::timeout, &app, [&app] {
            if (app.idle())
                QCoreApplication::exit(app.outputFailed ? 1 : 0);
        });
        timer->start(180);
    }
}

void CaptureApp::localCommand(const QStringList& args)
{
    const auto cmd = args.value(0, u"--capture"_s);
    if (cmd == u"--quit") {
        if (standalone) {
            shutdown();
            QCoreApplication::exit();
        } else {
            m_capture->cancelAll();
        }
    } else if (cmd == u"--settings") {
        showSettings();
    } else if (cmd == u"--pin") {
        if (args.size() > 1)
            pinPicture(args[1], false, 0, true);
        else if (!m_capture->pinByHotkey())
            pinCurrentImage();
    } else if (cmd == u"--restore") {
        pinNextFromHistory(true);
    } else if (cmd == u"--restore-draft") {
        m_capture->restoreDraft();
    } else if (cmd == u"--show-pins") {
        pins().showAllGroups();
        pins().setAllHidden(false);
        pins().clearClickThrough();
    } else if (cmd == u"--close-pins") {
        pins().closeAll();
    } else if (cmd == u"--ocr") {
        startOcr(OcrMode::Read);
    } else if (cmd == u"--translate-selection") {
        const quint64 turn=property("selectionTurn").toULongLong()+1;
        setProperty("selectionTurn",turn);
        capture::dispatch(this,capture::selectedWords,[this,turn](const QString& words) {
            if (turn!=property("selectionTurn").toULongLong()) return;
            const auto out=capture::currentOutputs();
            if (out.empty()) return;
            showCaptureOcr({},1,QRect(out.front().pixels.center(),QSize(1,1)));
            auto& reader=captureOcr();
            if (words.isEmpty() || words.size()>capture::CaptureOcr::kMaxTranslate) {
                reader.showTexts({},tr("划词翻译"),tr("请先选中不超过 3000 字的文本，再试一次。"));
                return;
            }
            reader.showText(words);
            reader.translate(words);
        });
    } else if (cmd == u"--translate") {
        startOcr(OcrMode::Translate);
    } else if (cmd == u"--table") {
        startOcr(OcrMode::ReadTable);
    } else if (cmd == u"--record") {
        m_capture->triggerRecord();
    } else if (cmd == u"--present") {
        togglePresenter();
    } else if (cmd == u"--long") {
        m_capture->triggerLong();
    } else if (cmd == u"--delay") {
        m_capture->startDelayed();
    } else if (cmd == u"--capture" || cmd == u"--copy-file") {
        m_capture->platform->copyAsFile = cmd == u"--copy-file";
        m_capture->trigger();
    } else if (cmd == u"--fullscreen" || cmd == u"--window") {
        if (m_capture->busy() || m_capture->platform->freezing) {
            m_capture->trigger();
            return;
        }
        const bool window = cmd == u"--window";
        m_capture->platform->explicitPath = args.value(1);
        if (args.value(1).isEmpty())
            startWholeCapture(window);
        else
            m_capture->triggerWhole(window ? capture::Capture::Whole::Window : capture::Capture::Whole::Screen, u"save"_s);
    } else {
        outputError(u"Unknown command"_s);
    }
}
}
