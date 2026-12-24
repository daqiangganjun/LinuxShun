#include "Runner.h"
#include <QCoreApplication>
#include <QVariant>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::plugin {
struct Runner::Child {
    QProcess process;
    QByteArray output, errors;
    QStringList tail;
    quint64 id = 0;
    bool overlong = false;
};

Runner::Runner(QString exe, QObject* parent) : Runner(std::move(exe), false, 1, parent) {}
Runner::Runner(QString exe, bool elevated, std::uint64_t first, QObject* parent)
    : QObject(parent), m_exe(std::move(exe)), m_elevated(elevated), m_nextInstance(first) {}
Runner::~Runner() { shutdown(); }

bool Runner::start(QString* error)
{
    if (m_elevated) {
        if (error) *error = u"Elevated plugins are unavailable on Linux"_s;
        return false;
    }
    m_stopping = false;
    m_ready = true;
    m_tokenSource = TokenSource::Plain;
    QTimer::singleShot(0, this, &Runner::ready);
    return true;
}

std::uint64_t Runner::launch(const Spec& spec)
{
    const auto id = m_nextInstance++;
    const auto path = QCoreApplication::applicationDirPath() + u"/WinShunCapture"_s;
    const QFileInfo exe(path);
    if (!running() || spec.exe != path || spec.args != QStringList{u"--plugin"_s}
        || !exe.isFile() || !exe.isExecutable() || exe.canonicalFilePath() != path
        || spec.strict || spec.elevated || (m_child && m_child->process.state() != QProcess::NotRunning)) {
        QTimer::singleShot(0, this, [this,id,path] { emit failed(id, u"launch"_s, EACCES, u"invalid capture executable"_s, path); });
        return id;
    }
    m_child = std::make_unique<Child>();
    auto* child = m_child.get();
    child->id = id;
    auto* process = &child->process;
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto& [key,value] : spec.env) env.insert(key, value);
    process->setProcessEnvironment(env);
    process->setWorkingDirectory(spec.cwd);
    const auto owner = getpid();
    process->setChildProcessModifier([owner] {
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != owner) _exit(125);
    });
    connect(process, &QProcess::started, this, [this,id,process] { emit started(id, process->processId()); });
    connect(process, &QProcess::errorOccurred, this, [this,id,path](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            QTimer::singleShot(0, this, [this,id,path] { emit failed(id, u"exec"_s, ENOEXEC, {}, path); });
    });
    auto drain = [this,child,id] {
        child->output += child->process.readAllStandardOutput();
        child->errors += child->process.readAllStandardError();
        for (;;) {
            auto end = child->output.indexOf('\n');
            if ((end < 0 ? child->output.size() : end) > 16*1024*1024) {
                child->overlong = true;
                child->process.kill();
                return;
            }
            if (end < 0) break;
            const auto bytes = child->output.first(end);
            child->output.remove(0,end+1);
            emit line(id, bytes);
        }
        for (;;) {
            const auto end = child->errors.indexOf('\n');
            if (end < 0) break;
            auto text = QString::fromUtf8(child->errors.first(qMin(end,qsizetype(4096))));
            child->errors.remove(0,end+1);
            if (qEnvironmentVariableIsSet("WINSHUN_NESTED") && qEnvironmentVariableIsSet("WINSHUN_APP_TEST")) {
                if (text.startsWith(u"Editor: settled")) qApp->setProperty("editorShown", true);
                if (text.startsWith(u"Editor: closed")) qApp->setProperty("editorShown", false);
                if (text == u"Capture overlay prepared") qApp->setProperty("overlayReady", true);
                if (text.startsWith(u"Capture presented ")) qApp->setProperty("overlayFrame",text.section(u' ',-1).toLongLong());
                if (text.startsWith(u"Capture latency ")) qInfo().noquote() << text;
            }
            child->tail.append(text);
            if (child->tail.size()>16) child->tail.removeFirst();
            emit stderrLine(id, text);
        }
        child->errors.truncate(4096);
    };
    connect(process, &QProcess::readyReadStandardOutput, this, drain);
    connect(process, &QProcess::readyReadStandardError, this, drain);
    connect(process, &QProcess::finished, this, [this,id,drain,child](int code, QProcess::ExitStatus status) {
        drain();
        const auto report = child->tail;
        const bool tooLong = child->overlong;
        QTimer::singleShot(0, this, [this,id,code,status,report,tooLong] {
            emit instanceExited(id, status == QProcess::CrashExit ? 128 + code : code, report, tooLong);
        });
    });
    process->start(path, spec.args);
    return id;
}
void Runner::send(std::uint64_t instance, const QByteArray& bytes)
{
    if (m_child && instance == m_child->id && m_child->process.write(bytes + '\n') < 0)
        m_child->process.kill();
}
void Runner::stop(std::uint64_t instance)
{
    if (m_child && instance == m_child->id) m_child->process.kill();
}
void Runner::shutdown()
{
    if (std::exchange(m_stopping, true)) return;
    if (m_child) {
        auto& process = m_child->process;
        disconnect(&process,nullptr,this,nullptr);
        if (process.state() != QProcess::NotRunning) {
            process.closeWriteChannel();
            if (!process.waitForFinished(1500)) { process.kill(); process.waitForFinished(1000); }
        }
    }
    m_ready = false;
}
}
