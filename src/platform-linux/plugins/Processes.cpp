#include "Processes.h"
#include "Desktop.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QThread>
#include <QScopeGuard>
#include <poll.h>
#include <sys/syscall.h>
#include <optional>
#include <map>
#include <cstring>

using namespace Qt::StringLiterals;
namespace kill {
namespace {
using Pid = unsigned long;
struct Sample {
    Pid pid, parent;
    quint64 started, ticks, rss;
    std::wstring name;
};
std::map<Pid, double> usage;

QString proc(Pid id) { return u"/proc/%1/"_s.arg(id); }
std::optional<Sample> sample(Pid pid)
{
    if (pid <= 1 || pid > INT_MAX || pid == Pid(getpid()) || getuid() != geteuid()) return {};
    auto dir = proc(pid);
    if (QFileInfo(dir).ownerId() != getuid()) return {};
    QFile status(dir + u"status");
    if (!status.open(QIODevice::ReadOnly)) return {};
    const auto uid = QByteArray::number(getuid());
    bool owned = false;
    for (const auto& line : status.readAll().split('\n')) {
        if (!line.startsWith("Uid:")) continue;
        auto ids = line.simplified().split(' ');
        owned = ids.size() == 5 && ids[1] == uid && ids[2] == uid && ids[3] == uid && ids[4] == uid;
        break;
    }
    QFile file(dir + u"stat");
    if (!owned || !file.open(QIODevice::ReadOnly)) return {};
    auto stat = file.readAll();
    auto close = stat.lastIndexOf(')');
    auto fields = stat.mid(close+2).split(' ');
    if (close < 0 || fields.size() < 22 || fields[0] == "Z") return {};
    auto name = QString::fromUtf8(stat.mid(stat.indexOf('(')+1,close-stat.indexOf('(')-1));
    return Sample{pid,fields[1].toULong(),fields[19].toULongLong(),fields[11].toULongLong()+fields[12].toULongLong(),
        fields[21].toULongLong()*sysconf(_SC_PAGESIZE),name.toStdWString()};
}
std::map<Pid, Sample> ownedProcesses()
{
    std::map<Pid, Sample> result;
    for (const auto& name : QDir(u"/proc"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (auto s = sample(name.toULong())) result.emplace(s->pid,*s);
    }
    return result;
}
bool essential(const Sample& s)
{
    // comm 只保留前 15 字节。再按 exe 复核，避免程序改过线程名时漏掉会话进程。
    static const QStringList protectedNames {
        u"systemd"_s,u"(sd-pam)"_s,u"dbus-daemon"_s,u"dbus-broker"_s,u"dbus-broker-lau"_s,
        u"kwin_wayland"_s,u"kwin_wayland_wr"_s,u"kwin_x11"_s,u"startplasma-way"_s,u"startplasma-x11"_s,
        u"Xwayland"_s,u"Xorg"_s,u"ksmserver"_s,u"plasmashell"_s,u"kded6"_s,u"kscreenlocker_g"_s,
        u"polkit-kde-auth"_s,u"org_kde_powerde"_s,u"linuxshun"_s,u"LinuxShun"_s
    };
    if (s.pid == Pid(getppid()) || protectedNames.contains(QString::fromStdWString(s.name),Qt::CaseInsensitive))
        return true;
    const auto exe = QFileInfo(proc(s.pid)+u"exe").symLinkTarget();
    return protectedNames.contains(QFileInfo(exe).fileName().left(15),Qt::CaseInsensitive);
}
}
std::string cpuUsage(Pid id) { return QString::number(usage[id],'f',1).toStdString(); }
std::vector<Process> snapshot()
{
    auto first = ownedProcesses();
    QElapsedTimer elapsed;
    elapsed.start();
    QThread::msleep(100);
    auto second = ownedProcesses();
    const double scale = 1.e11 / (elapsed.nsecsElapsed() * double(sysconf(_SC_CLK_TCK)));
    usage.clear();
    std::vector<Process> result;
    for (auto& [id, s] : second) {
        if (auto p = first.find(id); p != first.end() && p->second.started == s.started && s.ticks >= p->second.ticks)
            usage[id] = (s.ticks - p->second.ticks) * scale;
        result.push_back({id,s.name,s.rss});
    }
    return result;
}
std::wstring pathOf(Pid id) { return QFileInfo(proc(id)+u"exe").symLinkTarget().toStdWString(); }
Facts factsOf(Pid id)
{
    auto s = sample(id);
    if (!s) return {{},0,Reach::Protected};
    return {pathOf(id),s->started,essential(*s) ? Reach::Critical : Reach::Endable};
}
std::unordered_map<Pid,std::wstring> windowTitles()
{
    std::unordered_map<Pid,std::wstring> titles;
    for (const auto& w : ws::plugins::windows().windows())
        if (!(w.flags & ws::plugins::WindowInfo::SkipTaskbar) && !w.title.isEmpty()) titles.try_emplace(w.pid,w.title.toStdWString());
    return titles;
}
std::wstring descriptionOf(const std::wstring& path) { return QFileInfo(QString::fromStdWString(path)).fileName().toStdWString(); }
std::wstring errorText(Pid code) { return QString::fromUtf8(strerror(code)).toStdWString(); }

Ending end(Pid pid, std::uint64_t started, bool children)
{
    if (!started || pid > INT_MAX) return {Outcome::Denied};
    auto all = ownedProcesses();
    auto root = all.find(pid);
    if (root == all.end() || root->second.started != started) return {Outcome::Gone};
    if (essential(root->second)) return {Outcome::Critical};
    std::vector<Pid> tree{pid};
    if (children) {
        std::multimap<Pid,Pid> byParent;
        for (const auto& [id, s] : all) byParent.emplace(s.parent,id);
        for (size_t i = 0; i < tree.size(); ++i) {
            auto [it,last] = byParent.equal_range(tree[i]);
            for (; it != last; ++it)
                if (all.at(it->second).started >= all.at(tree[i]).started) tree.push_back(it->second);
        }
    }
    for (Pid id : tree)
        if (essential(all.at(id))) return {Outcome::Critical};
    std::vector<pollfd> fds;
    auto cleanup = qScopeGuard([&] { for (auto& fd : fds) close(fd.fd); });
    int left = 0;
    for (Pid id : tree) {
        int fd = syscall(SYS_pidfd_open, int(id), 0);
        if (fd < 0) {
            if (id == pid) return {errno == ESRCH ? Outcome::Gone : Outcome::Failed, unsigned(errno)};
            if (errno != ESRCH) ++left;
            continue;
        }
        auto now = sample(id);
        // 预检整棵树，避免先关掉受保护进程的父进程或它的子树。
        if (now && essential(*now)) {
            close(fd);
            return {Outcome::Critical};
        }
        if (!now || now->started != all.at(id).started) {
            close(fd);
            if (id == pid) return {Outcome::Denied};
            if (now) ++left;
            continue;
        }
        fds.push_back({fd,POLLIN,0});
    }
    // 先统一温和退出，所有子进程共用一个宽限期，避免按进程数叠加超时。
    for (auto sig : {SIGTERM,SIGKILL}) {
        for (auto it = fds.rbegin(); it != fds.rend(); ++it) {
            if (it->revents) continue;
            if (syscall(SYS_pidfd_send_signal,it->fd,sig,nullptr,0) < 0 && errno != ESRCH) {
                if (it->fd == fds.front().fd) return {errno == EPERM ? Outcome::Denied : Outcome::Failed,unsigned(errno)};
            }
        }
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 700) {
            std::vector<pollfd> pending;
            for (auto& fd : fds) if (!poll(&fd,1,0)) pending.push_back(fd);
            if (pending.empty()) break;
            poll(pending.data(),pending.size(),std::max(0,700-int(timer.elapsed())));
        }
        for (auto& fd : fds) poll(&fd,1,0);
    }
    if (!fds.front().revents) return {Outcome::Failed,ETIMEDOUT};
    for (auto& fd : fds) if (!fd.revents) ++left;
    return {Outcome::Ended,0,left};
}
}
