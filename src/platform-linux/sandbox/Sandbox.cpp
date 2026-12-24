#include "Sandbox.h"
#include "Filter.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTimeZone>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <linux/close_range.h>
#include <linux/landlock.h>
#include <linux/openat2.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::plugin::sandbox {
namespace {
QString& bubblewrap()
{
    static QString path = u"/usr/bin/bwrap"_s;
    return path;
}

// 只接受 root 所有、别人改不了的程序：它在沙箱之外运行。
bool trusted(const QString& path)
{
    struct stat st {};
    return !::stat(QFile::encodeName(path), &st) && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 022)
        && !::access(QFile::encodeName(path), X_OK);
}

Fd memory(const char* name, const QByteArray& bytes)
{
    Fd fd(::memfd_create(name, MFD_CLOEXEC));
    if (!fd || ::write(fd.get(), bytes.constData(), std::size_t(bytes.size())) != bytes.size() || ::lseek(fd.get(), 0, SEEK_SET))
        return Fd();
    return fd;
}

// 逐级打开，途中不允许符号链接：插件改得动的目录里，路径可能在检查之后被换掉。
Fd exactly(const QString& path)
{
    open_how how {};
    how.flags = O_PATH | O_CLOEXEC;
    how.resolve = RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
    return Fd(int(::syscall(SYS_openat2, AT_FDCWD, QFile::encodeName(path).constData(), &how, sizeof how)));
}

// 联网的插件和本机共用网络命名空间，抽象套接字（X11、旧式总线）和端口监听改由 Landlock 限制。
Fd networkFence(const Policy& policy, QString* error)
{
    const auto version = ::syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION);
    if (version < 6) {
        *error = u"内核不支持隔离本机套接字（需要 Landlock ABI 6，Linux 6.12 或更新），不能给插件联网权限"_s;
        return Fd();
    }
    landlock_ruleset_attr rules {};
    rules.scoped = LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET | LANDLOCK_SCOPE_SIGNAL;
    const bool anyPort = policy.listen && policy.tcpPorts.isEmpty();
    if (!anyPort) rules.handled_access_net |= LANDLOCK_ACCESS_NET_BIND_TCP;
    if (!policy.network) rules.handled_access_net |= LANDLOCK_ACCESS_NET_CONNECT_TCP;
    Fd fd(int(::syscall(SYS_landlock_create_ruleset, &rules, sizeof rules, 0)));
    bool ok = bool(fd);
    if (ok && policy.listen && !anyPort) {
        for (const auto& [first, last] : policy.tcpPorts) {
            for (unsigned port = first; ok && port <= last; ++port) {
                const landlock_net_port_attr allowed {LANDLOCK_ACCESS_NET_BIND_TCP, port};
                ok = !::syscall(SYS_landlock_add_rule, fd.get(), LANDLOCK_RULE_NET_PORT, &allowed, 0);
            }
        }
    }
    if (ok) return fd;
    *error = u"建立网络隔离失败（错误 %1）"_s.arg(errno);
    return Fd();
}

bool userManager()
{
    const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return !runtime.isEmpty() && QFileInfo::exists(runtime + u"/systemd/private"_s) && trusted(u"/usr/bin/systemd-run"_s);
}
}

Fd::~Fd()
{
    if (m_fd >= 0) ::close(m_fd);
}

void setBubblewrap(const QString& path) { bubblewrap() = path; }

bool available(QString* why)
{
    if (trusted(bubblewrap())) return true;
    if (why) *why = u"没有可用的 bubblewrap，不能隔离第三方插件，已拒绝启动。请安装 bubblewrap 软件包后重试"_s;
    return false;
}

int Cell::inherit(Fd fd)
{
    m_fds.push_back(std::move(fd));
    return m_fds.back().get();
}

std::unique_ptr<Cell> Cell::make(const Policy& policy, const Command& command, QString* error)
{
    QString ignored;
    if (!error) error = &ignored;
    const auto fail = [&](const QString& why) -> std::unique_ptr<Cell> {
        *error = why;
        return nullptr;
    };
    if (!available(error)) return nullptr;
    std::unique_ptr<Cell> cell(new Cell);
    cell->m_memoryMB = std::clamp(policy.memoryMB, 32, 16384);

    // 参数经描述符传给 bwrap：设置里的密钥不出现在进程列表，插件自定的环境变量也碰不到外层程序。
    QByteArray list;
    bool sane = true;
    const auto add = [&](auto&&... parts) {
        const auto one = [&](const QByteArray& part) {
            sane = sane && !part.contains('\0');
            list += part + '\0';
        };
        (one(QByteArray(parts)), ...);
    };
    const auto name = [](const QString& path) { return QFile::encodeName(path); };
    const auto bindFd = [&](const QString& from, const QString& to, bool write) {
        Fd fd = exactly(from);
        if (!fd) return false;
        add(write ? "--bind-fd" : "--ro-bind-fd", QByteArray::number(cell->inherit(std::move(fd))), name(to));
        return true;
    };
    // 系统里的链接在宿主一侧解析，沙箱里只有目标。
    const auto systemBind = [&](const QString& path) {
        const auto real = QFileInfo(path).canonicalFilePath();
        if (!real.isEmpty()) add("--ro-bind-try", name(real), name(path));
    };

    add("--unshare-user", "--unshare-pid", "--unshare-ipc", "--unshare-uts", "--unshare-cgroup-try", "--disable-userns",
        "--die-with-parent", "--cap-drop", "ALL", "--hostname", "plugin", "--clearenv");
    const bool shared = policy.network || policy.listen;
    if (!shared) add("--unshare-net");
    add("--ro-bind", "/usr", "/usr");
    for (const char* folder : {"bin", "sbin", "lib", "lib64", "lib32"}) {
        const auto path = u'/' + QString::fromLatin1(folder);
        const QFileInfo info(path);
        if (info.isSymLink()) add("--symlink", "usr/" + QByteArray(folder), name(path));
        else if (info.isDir()) systemBind(path);
    }
    for (const char* file : {"alternatives", "fonts", "ld.so.cache", "ld.so.conf", "ld.so.conf.d", "locale.alias", "localtime",
             "mime.types", "nsswitch.conf", "os-release", "python3", "ssl/certs", "ssl/openssl.cnf", "pki/tls/certs"})
        systemBind(u"/etc/"_s + QString::fromLatin1(file));
    if (shared) {
        for (const char* file : {"resolv.conf", "hosts", "host.conf", "gai.conf", "services", "protocols"})
            systemBind(u"/etc/"_s + QString::fromLatin1(file));
    }
    add("--proc", "/proc", "--dev", "/dev", "--size", "67108864", "--tmpfs", "/tmp", "--dir", "/var", "--symlink", "../tmp", "/var/tmp",
        "--perms", "0700", "--size", "1048576", "--tmpfs", "/run/plugin");
    const auto ids = QByteArray::number(::getuid()) + ':' + QByteArray::number(::getgid());
    Fd people = memory("passwd", "plugin:x:" + ids + "::" + name(policy.dataDir) + ":/usr/sbin/nologin\n");
    Fd groups = memory("group", "plugin:x:" + QByteArray::number(::getgid()) + ":\n");
    if (!people || !groups) return fail(u"建立沙箱失败（错误 %1）"_s.arg(errno));
    add("--ro-bind-data", QByteArray::number(cell->inherit(std::move(people))), "/etc/passwd");
    add("--ro-bind-data", QByteArray::number(cell->inherit(std::move(groups))), "/etc/group");

    for (const QString& folder : policy.runtimeDirs)
        add("--ro-bind", name(folder), name(folder));
    // 授权的文件夹在前，插件自己的目录在后：后者的只读保护不会被盖掉。
    auto grants = policy.grants;
    std::ranges::stable_sort(grants, {}, [](const Grant& g) { return g.path.size(); });
    for (const Grant& grant : grants) {
        if (!bindFd(grant.path, grant.path, grant.write))
            return fail(u"不能打开授权给插件的 %1（错误 %2）。路径里不能有符号链接"_s.arg(grant.path).arg(errno));
    }
    // 插件与数据目录由宿主管理，插件换不掉它们本身，开发时的链接先解析成真实位置。
    const auto own = [&](const QString& path, bool write) {
        return !path.isEmpty() && bindFd(QFileInfo(path).canonicalFilePath(), path, write);
    };
    if (!own(policy.dataDir, true) || !own(policy.pluginDir, false) || (!policy.packagesDir.isEmpty() && !own(policy.packagesDir, policy.packagesWritable)))
        return fail(u"不能打开插件目录（错误 %1），请检查权限"_s.arg(errno));
    // 不给 Wayland：KWin 对带安全上下文的客户端照样公布剪贴板监听、按键状态和显示器配置接口。
    // ui 权限只对应宿主代画的窗口。
    add("--setenv", "QT_QPA_PLATFORM", "offscreen");
    add("--remount-ro", "/");

    const auto lang = qEnvironmentVariable("LANG");
    QByteArray path = "/usr/local/bin:/usr/bin:/bin";
    for (const QString& folder : policy.runtimeDirs) path.prepend(name(folder) + "/bin:");
    QList<std::pair<QByteArray, QByteArray>> env {
        {"PATH", path}, {"HOME", name(policy.dataDir)}, {"USER", "plugin"}, {"LOGNAME", "plugin"}, {"TMPDIR", "/tmp"},
        {"XDG_RUNTIME_DIR", "/run/plugin"}, {"XDG_CACHE_HOME", "/tmp/.cache"}, {"TZ", QTimeZone::systemTimeZoneId()},
        {"LANG", lang.isEmpty() || lang == u"C" || lang == u"POSIX" ? "C.UTF-8" : lang.toUtf8()}};
    if (policy.network) {
        for (const char* key : {"http_proxy", "https_proxy", "all_proxy", "no_proxy", "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY"}) {
            const auto value = qgetenv(key);
            if (!value.isEmpty() && !value.contains('@')) env.append({key, value}); // 带密码的代理不交给插件
        }
    }
    for (const auto& [key, value] : command.env) env.append({key.toUtf8(), value.toUtf8()});
    for (const auto& [key, value] : env) {
        if (key.isEmpty() || key.contains('=')) return fail(u"插件清单里的环境变量名不对"_s);
        add("--setenv", key, value);
    }
    add("--chdir", name(command.cwd.isEmpty() ? policy.pluginDir : command.cwd));

    Fd filter = memory("seccomp", syscallFilter(policy.processes));
    if (!filter || syscallFilter(policy.processes).isEmpty()) return fail(u"这个处理器架构还没有系统调用规则，已拒绝启动"_s);
    add("--seccomp", QByteArray::number(cell->inherit(std::move(filter))));
    if (!sane) return fail(u"插件的参数里有空字符"_s);
    Fd arguments = memory("arguments", list);
    if (!arguments) return fail(u"建立沙箱失败（错误 %1）"_s.arg(errno));
    QStringList run {bubblewrap(), u"--args"_s, QString::number(cell->inherit(std::move(arguments))), u"--"_s};
    cell->m_scoped = userManager();
    if (cell->m_scoped) {
        static int serial = 0;
        auto unit = policy.id;
        for (QChar& c : unit)
            if (!((c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'.')) c = u'_';
        run = QStringList {u"/usr/bin/systemd-run"_s, u"--user"_s, u"--scope"_s, u"--quiet"_s, u"--collect"_s,
            u"--unit=linuxshun-plugin-%1-%2-%3"_s.arg(unit).arg(::getpid()).arg(++serial), u"--description=LinuxShun plugin "_s + policy.id,
            u"--property=MemoryMax=%1M"_s.arg(cell->m_memoryMB), u"--property=MemorySwapMax=0"_s,
            u"--property=CPUQuota=%1%"_s.arg(policy.cpuPercent), u"--property=TasksMax=%1"_s.arg(policy.tasks), u"--"_s}
            + run;
    } else {
        run << u"/usr/bin/prlimit"_s << u"--nproc=%1"_s.arg(policy.tasks) << u"--"_s;
    }
    if (shared) {
        cell->m_landlock = networkFence(policy, error);
        if (!cell->m_landlock) return nullptr;
    }
    run << command.program;
    cell->m_program = run.takeFirst();
    cell->m_args = run + command.args;
    return cell;
}

// bwrap 的子进程到启动末尾才设置随父进程退出，只结束外层会漏下它，已停用的插件还会接着跑起来。
void Cell::kill(QProcess& process)
{
    const auto group = pid_t(process.processId());
    if (group > 1) ::kill(-group, SIGKILL);
    process.kill();
    if (group > 1) ::kill(-group, SIGKILL); // 第一次时它可能还没成组
}

void Cell::attach(QProcess& process) const
{
    process.setProgram(m_program);
    process.setArguments(m_args);
    process.setWorkingDirectory(u"/"_s);
    // 外层只剩 systemd-run 和 bwrap 需要的变量。
    QProcessEnvironment env;
    env.insert(u"PATH"_s, u"/usr/bin:/bin"_s);
    env.insert(u"LANG"_s, u"C.UTF-8"_s);
    if (m_scoped) {
        for (const auto& key : {u"XDG_RUNTIME_DIR"_s, u"DBUS_SESSION_BUS_ADDRESS"_s})
            if (qEnvironmentVariableIsSet(key.toLatin1())) env.insert(key, qEnvironmentVariable(key.toLatin1()));
    }
    process.setProcessEnvironment(env);
    std::vector<int> fds;
    for (const Fd& fd : m_fds) fds.push_back(fd.get());
    const rlim_t data = m_scoped ? RLIM_INFINITY : rlim_t(m_memoryMB) << 20;
    process.setChildProcessModifier([fds = std::move(fds), fence = m_landlock.get(), data, owner = ::getpid()] {
        // 宿主继承来的描述符（终端、日志）可能没有 CLOEXEC，不能跟进沙箱。
        if (::syscall(SYS_close_range, 3u, ~0u, CLOSE_RANGE_CLOEXEC)) ::_exit(125);
        for (const int fd : fds)
            if (::fcntl(fd, F_SETFD, 0)) ::_exit(125);
        const rlimit none {0, 0}, files {1024, 4096}, heap {data, data};
        if (::setrlimit(RLIMIT_CORE, &none) || ::setrlimit(RLIMIT_NOFILE, &files) || ::setrlimit(RLIMIT_DATA, &heap)) ::_exit(125);
        // 脱离终端，并自成一个进程组，见 kill。
        if (::setsid() < 0 || ::prctl(PR_SET_PDEATHSIG, SIGKILL) || ::getppid() != owner) ::_exit(125);
        if (fence >= 0 && (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || ::syscall(SYS_landlock_restrict_self, fence, 0))) ::_exit(125);
    });
}

qint64 treeMemory(qint64 pid, bool own)
{
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    qint64 pages = 0;
    QList<qint64> waiting {pid};
    for (int seen = 0; !waiting.isEmpty() && seen < 512; ++seen) {
        const auto base = u"/proc/%1"_s.arg(waiting.takeLast());
        const auto fields = read(base + u"/statm"_s).split(' ');
        pages += fields.value(1).toLongLong() - (own ? fields.value(2).toLongLong() : 0);
        for (const auto& thread : QDir(base + u"/task"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const auto& child : read(base + u"/task/"_s + thread + u"/children"_s).split(' '))
                if (child.toLongLong() > 0) waiting.append(child.toLongLong());
        }
    }
    return pages * ::sysconf(_SC_PAGESIZE);
}
}
