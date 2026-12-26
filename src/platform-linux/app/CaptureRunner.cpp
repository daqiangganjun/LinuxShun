#include "Runner.h"
#include "BundledPlugins.h"
#include "../sandbox/Sandbox.h"
#include <QDeadlineTimer>
#include "../gestures/HostPulse.h"
#include "desktop/Select.h"
#include <QCoreApplication>
#include <QDir>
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
    HostPulse pulse;
    QByteArray output, errors;
    QStringList tail;
    quint64 id = 0;
    bool overlong = false;
    std::unique_ptr<sandbox::Cell> cell; // 第三方插件的沙箱，和进程同寿命
    QTimer watch;
    void kill()
    {
        if (cell) sandbox::Cell::kill(process);
        else process.kill();
    }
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
    const auto path = spec.exe;
    std::unique_ptr<sandbox::Cell> cell;
    if (spec.policy) {
        QString why;
        if (running()) cell = sandbox::Cell::make(*spec.policy, {spec.exe, spec.args, spec.cwd, spec.env}, &why);
        if (!cell) {
            QTimer::singleShot(0, this, [this,id,path,why] { emit failed(id, u"sandbox"_s, EACCES, why, path); });
            return id;
        }
    }
    const bool gestures=!cell && QFileInfo(spec.cwd).fileName()==u"linuxshun.gestures";
    if (gestures && (spec.strict || std::ranges::any_of(m_children,[&](const auto& pair){
        const auto& process=pair.second->process;
        return process.program()==path && process.state()!=QProcess::NotRunning;
    }))) {
        QTimer::singleShot(0,this,[this,id,path]{emit failed(id,u"launch"_s,EBUSY,u"Gesture instance already active"_s,path);});
        return id;
    }
    if (!running() || spec.elevated || path.isEmpty()
        || (!cell && bundled::program(spec.cwd, QFileInfo(spec.cwd).fileName(), QFileInfo(path).fileName()) != path)) {
        QTimer::singleShot(0, this, [this,id,path] { emit failed(id, u"launch"_s, EACCES, u"invalid bundled executable"_s, path); });
        return id;
    }
    auto* child = (m_children[id] = std::make_unique<Child>()).get();
    child->id = id;
    auto* process = &child->process;
    QString program=path;
    QStringList args=spec.args;
    if (cell) {
        child->cell = std::move(cell);
        child->cell->attach(*process);
        program = process->program();
        args = process->arguments();
        if (!child->cell->scoped()) {
            connect(&child->watch, &QTimer::timeout, process, [child] {
                if (sandbox::treeMemory(child->process.processId(), true) <= qint64(child->cell->memoryMB()) << 20) return;
                child->tail.append(u"Memory limit exceeded: %1 MB"_s.arg(child->cell->memoryMB()));
                child->kill();
            });
            child->watch.start(500);
        }
    } else {
    auto env = QProcessEnvironment::systemEnvironment();
    for (const auto& [key,value] : spec.env) env.insert(key, value);
    // 用户强制的写在前面，仍然优先。
    if (const auto chosen = desktop::selection(); !chosen.isEmpty()) {
        const auto key = u"LINUXSHUN_BACKEND"_s;
        const auto forced = env.value(key);
        env.insert(key, forced.isEmpty() ? QString::fromLatin1(chosen) : forced + u',' + QString::fromLatin1(chosen));
    }
    if (spec.strict) {
        const auto data=env.value(u"WS_DATA_DIR"_s);
        const auto temp=data+u"/tmp"_s;
        if (!QFileInfo(u"/usr/bin/bwrap"_s).isExecutable() || data.isEmpty() || QFileInfo(data).canonicalFilePath()!=data
            || !QDir().mkpath(temp) || QFileInfo(temp).canonicalFilePath()!=temp) {
            QTimer::singleShot(0,this,[this,id,path]{
                m_children.erase(id);
                emit failed(id,u"sandbox"_s,EACCES,u"沙箱没有建立，请检查 bubblewrap 和插件数据目录的权限"_s,path);
            });
            return id;
        }
        program=u"/usr/bin/bwrap"_s;
        QStringList box{u"--die-with-parent"_s,u"--unshare-pid"_s,u"--unshare-ipc"_s,
            u"--ro-bind"_s,u"/"_s,u"/"_s,u"--proc"_s,u"/proc"_s,u"--dev"_s,u"/dev"_s,
            u"--bind"_s,data,data};
        if (!spec.network) box<<u"--unshare-net"_s;
        if (!spec.ui) {
            for (auto key : {"WAYLAND_DISPLAY","DISPLAY","DBUS_SESSION_BUS_ADDRESS","XDG_RUNTIME_DIR"}) env.remove(QString::fromLatin1(key));
            env.insert(u"QT_QPA_PLATFORM"_s,u"offscreen"_s);
        }
        env.insert(u"TMPDIR"_s,temp);
        env.insert(u"XDG_CACHE_HOME"_s,temp);
        box<<u"--"_s<<path;
        args=box+args;
    }
    env.remove(u"WS_GESTURE_PULSE"_s);
    if (gestures && !child->pulse.attach(env,*process)) {
        m_children.erase(id);
        QTimer::singleShot(0,this,[this,id,path]{emit failed(id,u"pulse"_s,EMFILE,{},path);});
        return id;
    }
    process->setProcessEnvironment(env);
    process->setWorkingDirectory(spec.cwd);
    const auto owner = getpid();
    process->setChildProcessModifier([owner,fd=child->pulse.inherited()] {
        if (fd>=0 && fcntl(fd,F_SETFD,0)) _exit(125);
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != owner) _exit(125);
    });
    }
    connect(process, &QProcess::started, this, [this,id,process] { emit started(id, process->processId()); });
    connect(process, &QProcess::errorOccurred, this, [this,id,path](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            QTimer::singleShot(0, this, [this,id,path] { m_children.erase(id); emit failed(id, u"exec"_s, ENOEXEC, {}, path); });
    });
    auto drain = [this,child,id] {
        child->output += child->process.readAllStandardOutput();
        child->errors += child->process.readAllStandardError();
        const auto text = std::exchange(child->output, {});
        for (qsizetype from = 0;;) {
            const auto end = text.indexOf('\n', from);
            if ((end < 0 ? text.size() : end) - from > 16*1024*1024) {
                child->overlong = true;
                child->kill();
                return;
            }
            if (end < 0) {
                child->output = text.sliced(from);
                break;
            }
            emit line(id, text.sliced(from, end - from));
            from = end + 1;
        }
        for (;;) {
            const auto end = child->errors.indexOf('\n');
            if (end < 0) break;
            auto text = QString::fromUtf8(child->errors.first(qMin(end,qsizetype(4096))));
            child->errors.remove(0,end+1);
            if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED") && qEnvironmentVariableIsSet("LINUXSHUN_APP_TEST")) {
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
        child->watch.stop();
        if (child->cell && child->cell->scoped() && status == QProcess::NormalExit && code == 128 + SIGKILL)
            child->tail.append(u"Memory limit exceeded: %1 MB"_s.arg(child->cell->memoryMB()));
        const auto report = child->tail;
        const bool tooLong = child->overlong;
        QTimer::singleShot(0, this, [this,id,code,status,report,tooLong] {
            m_children.erase(id);
            emit instanceExited(id, status == QProcess::CrashExit ? 128 + code : code, report, tooLong);
        });
    });
    if (!spec.stdinOpen) process->setStandardInputFile(QProcess::nullDevice());
    process->start(program,args);
    return id;
}
void Runner::send(std::uint64_t instance, const QByteArray& bytes)
{
    if (auto it=m_children.find(instance); it!=m_children.end() && it->second->process.write(bytes + '\n') < 0)
        it->second->kill();
}
void Runner::stop(std::uint64_t instance)
{
    if (auto it=m_children.find(instance); it!=m_children.end()) {
        auto& child=it->second->process;
        if (it->second->cell) return it->second->kill(); // 宿主已经给过退出的时间，这里要立即结束整个沙箱
        child.closeWriteChannel();
        QTimer::singleShot(650,&child,[&child] {
            if (child.state()!=QProcess::NotRunning) child.kill();
        });
    }
}
void Runner::shutdown()
{
    if (std::exchange(m_stopping, true)) return;
    QDeadlineTimer deadline(1500);
    for (auto& [id,child] : m_children) {
        disconnect(&child->process,nullptr,this,nullptr);
        child->process.closeWriteChannel();
    }
    for (auto& [id,child] : m_children) {
        auto& process = child->process;
        if (process.state() != QProcess::NotRunning && !process.waitForFinished(int(deadline.remainingTime())))
            child->kill();
    }
    m_children.clear();
    m_ready = false;
}
}
