#include "DocExtractor.h"
#include "ContentIo.h"
#include "Unsupported.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QProcess>
#include <QScopeGuard>
#include <sys/prctl.h>
#include <sys/resource.h>

namespace ws {
using namespace std::chrono_literals;
bool posix::runExtractor(HANDLE file, std::chrono::milliseconds budget, bool background, unsigned page, std::uint64_t memoryLimit,
    std::uint32_t magic, std::uint64_t argument, std::uint64_t maxPayload, const std::function<bool()>& cancelled,
    extractproto::Status& status, std::string& payload, bool& retry)
{
    const auto stopped = [&] { return cancelled && cancelled(); };
    QProcess process;
    process.setUnixProcessParameters(QProcess::UnixProcessFlag::CloseFileDescriptors |
        QProcess::UnixProcessFlag::DisableCoreDumps | QProcess::UnixProcessFlag::ResetSignalHandlers);
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setChildProcessModifier([fd = posix::descriptor(file), background, memoryLimit] {
        const rlimit memory {memoryLimit, memoryLimit};
        if (dup2(fd, STDIN_FILENO) < 0 || setrlimit(RLIMIT_AS, &memory) || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
            _exit(125);
        if (background)
            setpriority(PRIO_PROCESS, 0, 5);
    });
    QDeadlineTimer deadline(budget);
    process.start(QString::fromStdWString(DocExtractor::programPath()),
        {QString::number(magic), QString::number(argument), QString::number(page)}, QIODevice::ReadOnly);
    if (!process.waitForStarted(3000)) {
        qWarning("Document extractor start failed: %s", qPrintable(process.errorString()));
        retry = true;
        return false;
    }
    extractproto::ResponseHeader reply;
    QByteArray data;
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(40);
        data += process.readAllStandardOutput();
        if (deadline.hasExpired() || stopped() || std::uint64_t(data.size()) > sizeof reply + maxPayload) {
            retry = stopped();
            if (!retry)
                qWarning("Document extractor exceeded time or output limit");
            process.kill();
            process.waitForFinished(2000);
            return false;
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() || data.size() < qsizetype(sizeof reply)) {
        qWarning("Document extractor failed (exit %d)", process.exitCode());
        return false;
    }
    std::memcpy(&reply, data.data(), sizeof reply);
    if (reply.magic != extractproto::kResponseMagic || reply.status > extractproto::Status::Failed ||
        reply.payloadBytes != data.size() - sizeof reply || reply.payloadBytes > maxPayload)
        return false;
    status = reply.status;
    payload.assign(data.constData() + sizeof reply, reply.payloadBytes);
    return true;
}

}
