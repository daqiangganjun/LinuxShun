#include <gio/gio.h> // 先于 Qt，避开 signals 宏
#include "ProgramFile.h"
#include "OpenUri.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcessEnvironment>
#include <QRegularExpression>

#include <elf.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>
#include <thread>
#include <vector>

using namespace Qt::StringLiterals;
namespace ws::opening {
namespace {
#if defined(__x86_64__)
constexpr int nativeMachine = EM_X86_64, compatibleMachine = EM_386;
#elif defined(__aarch64__)
constexpr int nativeMachine = EM_AARCH64, compatibleMachine = EM_ARM;
#else
constexpr int nativeMachine = EM_NONE, compatibleMachine = EM_NONE;
#endif

struct Header {
    bool program = false;
    int machine = EM_NONE;
    QByteArray loader; // PT_INTERP
};

template<class Ehdr, class Phdr>
QByteArray loaderOf(int fd, const char* bytes)
{
    Ehdr head;
    std::memcpy(&head, bytes, sizeof head);
    if (head.e_phentsize != sizeof(Phdr) || head.e_phnum > 256) return {};
    for (int i = 0; i < head.e_phnum; ++i) {
        Phdr part;
        if (::pread(fd, &part, sizeof part, off_t(head.e_phoff + i * sizeof part)) != sizeof part) return {};
        if (part.p_type != PT_INTERP || part.p_filesz < 2 || part.p_filesz > 4096) continue;
        QByteArray path(qsizetype(part.p_filesz), '\0');
        if (::pread(fd, path.data(), path.size(), off_t(part.p_offset)) != path.size()) return {};
        return QByteArray(path.constData());
    }
    return {};
}

Header headerOf(const QByteArray& path)
{
    Header result;
    // 不在管道、设备上阻塞。
    const int fd = ::open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return result;
    struct stat info {};
    char bytes[sizeof(Elf64_Ehdr)] {};
    if (!::fstat(fd, &info) && S_ISREG(info.st_mode) && ::pread(fd, bytes, sizeof bytes, 0) >= qsizetype(sizeof(Elf32_Ehdr))
        && !std::memcmp(bytes, ELFMAG, SELFMAG)) {
        Elf32_Ehdr head; // e_type、e_machine、e_entry 的前四字节两种位宽位置相同
        std::memcpy(&head, bytes, sizeof head);
        const bool wide = bytes[EI_CLASS] == ELFCLASS64;
        const bool appImage = bytes[8] == 'A' && bytes[9] == 'I' && (bytes[10] == 1 || bytes[10] == 2);
        result.machine = bytes[EI_DATA] == ELFDATA2LSB ? head.e_machine : EM_NONE;
        result.loader = wide ? loaderOf<Elf64_Ehdr, Elf64_Phdr>(fd, bytes) : loaderOf<Elf32_Ehdr, Elf32_Phdr>(fd, bytes);
        static const QRegularExpression library(u"\\.so(\\.[0-9]+)*$"_s);
        result.program = appImage || head.e_type == ET_EXEC
            || (head.e_type == ET_DYN && head.e_entry && !library.match(QFile::decodeName(path)).hasMatch());
    }
    ::close(fd);
    return result;
}

// 有程序专门声明了这种类型才算（含用户自己设的）；父类型的（十六进制编辑器等）不算。
bool claimed(const QByteArray& path)
{
    auto* file = g_file_new_for_path(path);
    auto* info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE, G_FILE_QUERY_INFO_NONE, nullptr, nullptr);
    bool found = false;
    if (info) {
        if (const char* type = g_file_info_get_content_type(info)) {
            auto* apps = g_app_info_get_recommended_for_type(type);
            found = apps != nullptr;
            g_list_free_full(apps, g_object_unref);
        }
        g_object_unref(info);
    }
    g_object_unref(file);
    return found;
}

bool noExec(const QByteArray& path)
{
    struct statvfs volume {};
    return !::statvfs(path.constData(), &volume) && (volume.f_flag & ST_NOEXEC);
}

Outcome classify(int status, const QByteArray& errors)
{
    const auto text = QString::fromLocal8Bit(errors);
    if (text.contains(u"libfuse.so.2"_s) || text.contains(u"AppImages require FUSE"_s)) return {Issue::NoFuse, {}};
    static const QRegularExpression library(u"error while loading shared libraries: ([^:\\n]+)"_s);
    if (const auto found = library.match(text); found.hasMatch()) return {Issue::MissingLibrary, found.captured(1)};
    return {Issue::ExitedEarly, WIFSIGNALED(status) ? u"signal %1"_s.arg(WTERMSIG(status)) : QString::number(WEXITSTATUS(status))};
}

// 回收子进程；头几秒内异常退出时报告。标准错误写进内存文件，之后定期清空，免得占内存。
void watch(pid_t pid, int errors, std::function<void(const Outcome&)> failed)
{
    std::thread([pid, errors, failed = std::move(failed)] {
        QElapsedTimer age;
        age.start();
        int status = 0;
        pid_t ended = 0;
        while (!(ended = ::waitpid(pid, &status, WNOHANG))) {
            const bool young = age.elapsed() < 5000;
            ::usleep(young ? 50'000 : 10'000'000);
            if (!young && errors >= 0 && ::ftruncate(errors, 0)) break;
        }
        if (ended == pid && failed && age.elapsed() < 5000 && (WIFSIGNALED(status) || WEXITSTATUS(status))) {
            QByteArray text(16384, '\0');
            const auto read = errors < 0 ? 0 : ::pread(errors, text.data(), text.size(), 0);
            text.truncate(read > 0 ? read : 0);
            qWarning("Program exited early with status %d", status);
            failed(classify(status, text));
        }
        if (errors >= 0) ::close(errors);
    }).detach();
}

Outcome start(const QByteArray& path, std::function<void(const Outcome&)> failed)
{
    std::vector<QByteArray> values;
    const auto environment = cleanEnvironment().toStringList();
    for (const auto& value : environment) values.push_back(value.toLocal8Bit());
    std::vector<char*> envp;
    for (auto& value : values) envp.push_back(value.data());
    envp.push_back(nullptr);
    char* argv[] = {const_cast<char*>(path.constData()), nullptr};
    const auto folder = path.left(std::max<qsizetype>(1, path.lastIndexOf('/')));
    const int errors = ::memfd_create("program-stderr", MFD_CLOEXEC);
    if (errors >= 0) ::fcntl(errors, F_SETFL, O_APPEND);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    if (errors >= 0) posix_spawn_file_actions_adddup2(&actions, errors, 2);
    else posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addchdir_np(&actions, folder.constData());
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t none, all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setsigdefault(&attributes, &all);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    const int error = ::posix_spawn(&pid, path.constData(), &actions, &attributes, argv, envp.data());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (error) {
        if (errors >= 0) ::close(errors);
        qWarning("Cannot start a program: %d", error);
        return {Issue::CannotStart, QString::fromLocal8Bit(std::strerror(error))};
    }
    watch(pid, errors, std::move(failed));
    return {};
}

QString architecture(int machine)
{
    switch (machine) {
    case EM_X86_64: return u"x86_64"_s;
    case EM_386: return u"x86（32 位）"_s;
    case EM_AARCH64: return u"ARM64"_s;
    case EM_ARM: return u"ARM（32 位）"_s;
    case EM_RISCV: return u"RISC-V"_s;
    default: return u"#%1"_s.arg(machine);
    }
}
}

bool isProgram(const QByteArray& path) { return headerOf(path).program; }

Outcome openFile(const QByteArray& path, std::function<void(const Outcome&)> failed)
{
    struct stat info {};
    if (!path.startsWith('/') || ::stat(path.constData(), &info)) return {Issue::Missing, {}};
    const auto header = S_ISREG(info.st_mode) ? headerOf(path) : Header();
    if (!header.program || claimed(path))
        return openUri(fileUri(path)) ? Outcome() : Outcome {Issue::NoHandler, {}};
    if (header.machine != nativeMachine && header.machine != compatibleMachine)
        return {Issue::WrongArchitecture, architecture(header.machine)};
    if (noExec(path)) return {Issue::NoExecMount, {}};
    if (::access(path.constData(), X_OK))
        return {info.st_uid == ::getuid() ? Issue::NeedsPermission : Issue::NotOwner, {}};
    if (!header.loader.isEmpty() && ::access(header.loader.constData(), F_OK))
        return {Issue::MissingLoader, QFile::decodeName(header.loader)};
    return start(path, std::move(failed));
}

Outcome allowProgram(const QByteArray& path)
{
    if (noExec(path)) return {Issue::NoExecMount, {}};
    const int fd = ::open(path.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return {Issue::CannotSetPermission, QString::fromLocal8Bit(std::strerror(errno))};
    struct stat info {};
    Outcome result;
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode)) result = {Issue::Missing, {}};
    else if (info.st_uid != ::getuid()) result = {Issue::NotOwner, {}};
    else if (::fchmod(fd, (info.st_mode & 07777) | S_IXUSR))
        result = {Issue::CannotSetPermission, QString::fromLocal8Bit(std::strerror(errno))};
    // 有些移动盘和网络共享会假装改成功。
    else if (::access(path.constData(), X_OK)) result = {Issue::CannotSetPermission, {}};
    ::close(fd);
    return result;
}

QString explain(const Outcome& outcome, const QString& name)
{
    QString text;
    switch (outcome.issue) {
    case Issue::None: return {};
    case Issue::Missing:
        text = QCoreApplication::translate("ws::Launcher", "找不到“%1”，它可能已被移动或删除。"); break;
    case Issue::NoHandler:
        text = QCoreApplication::translate("ws::Launcher", "没有能打开“%1”的程序，可在系统设置里为这种文件指定默认程序。"); break;
    case Issue::NeedsPermission:
        text = QCoreApplication::translate("ws::Launcher", "“%1”是程序文件，还没有运行权限。允许后会给它加上运行权限并启动，只对来源可信的文件这样做。"); break;
    case Issue::NotOwner:
        text = QCoreApplication::translate("ws::Launcher", "“%1”没有运行权限，而且属于别的用户。把它复制到自己的文件夹后再打开。"); break;
    case Issue::NoExecMount:
        text = QCoreApplication::translate("ws::Launcher", "“%1”所在的磁盘或共享禁止运行程序。把它复制到本机的主文件夹后再打开。"); break;
    case Issue::CannotSetPermission:
        text = QCoreApplication::translate("ws::Launcher", "没能给“%1”加上运行权限，这个位置可能是只读的，或是不支持权限的网络共享、移动盘。把它复制到本机的主文件夹后再打开。"); break;
    case Issue::WrongArchitecture:
        text = QCoreApplication::translate("ws::Launcher", "“%1”是给 %2 处理器编译的，在这台电脑上运行不了。请下载适合本机架构的版本。"); break;
    case Issue::MissingLoader:
        text = QCoreApplication::translate("ws::Launcher", "“%1”需要的系统组件 %2 不存在（常见于缺少 32 位运行库），请安装后再试。"); break;
    case Issue::CannotStart:
        text = QCoreApplication::translate("ws::Launcher", "“%1”没能启动（%2）。请确认文件完整，可重新下载。"); break;
    case Issue::NoFuse:
        text = QCoreApplication::translate("ws::Launcher", "“%1”需要 FUSE 2 才能运行。请从软件源安装 libfuse2（有的系统叫 libfuse2t64 或 fuse-libs）后再打开。"); break;
    case Issue::MissingLibrary:
        text = QCoreApplication::translate("ws::Launcher", "“%1”缺少运行库 %2，请从软件源安装它后再打开。"); break;
    case Issue::ExitedEarly:
        text = QCoreApplication::translate("ws::Launcher", "“%1”启动后马上异常退出了（退出码 %2）。在终端里运行它可以看到具体原因。"); break;
    }
    // 一次替换完，文件名里的 %2 不当占位符。
    return text.contains(u"%2"_s) ? text.arg(name, outcome.detail) : text.arg(name);
}
}
