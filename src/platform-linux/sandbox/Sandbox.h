#pragma once
// 第三方插件的隔离边界。默认全部拒绝，只放开 Policy 里逐项写明的内容。
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>
#include <utility>
#include <vector>

class QProcess;

namespace ws::plugin::sandbox {

struct Grant {
    QString path; // 不含符号链接的绝对路径
    bool write = false;
    bool operator==(const Grant&) const = default;
};

struct Policy {
    QString id;
    QString pluginDir; // 只读
    QString dataDir; // 可写
    QString packagesDir; // 插件自己的 Python 环境
    bool packagesWritable = false; // 仅安装依赖时
    QStringList runtimeDirs; // /usr 以外的解释器，只读
    QList<Grant> grants;
    bool network = false;
    bool listen = false;
    QList<std::pair<quint16, quint16>> tcpPorts; // 监听时能绑定的端口
    bool anyTcpPort = false; // 清单没写清端口，限制不了
    bool udp = false; // 只获准监听时能不能用 UDP。它也能向外发，端口限制不了。获准联网的总能用
    bool processes = true;
    int memoryMB = 512;
    int cpuPercent = 100;
    int tasks = 128;
};

struct Command {
    QString program;
    QStringList args;
    QString cwd;
    QList<std::pair<QString, QString>> env; // 只在沙箱内生效
};

class Fd {
public:
    explicit Fd(int fd = -1) : m_fd(fd) {}
    Fd(Fd&& other) noexcept : m_fd(std::exchange(other.m_fd, -1)) {}
    Fd& operator=(Fd&& other) noexcept { std::swap(m_fd, other.m_fd); return *this; }
    ~Fd();
    int get() const { return m_fd; }
    explicit operator bool() const { return m_fd >= 0; }

private:
    int m_fd;
};

// 一次启动持有的描述符。进程退出前不能销毁。
class Cell {
public:
    static std::unique_ptr<Cell> make(const Policy& policy, const Command& command, QString* error);
    void attach(QProcess& process) const;
    static void kill(QProcess& process); // 结束整个沙箱，正在启动的也算
    bool scoped() const { return m_scoped; } // 由 systemd 作用域限制资源
    int memoryMB() const { return m_memoryMB; }

private:
    Cell() = default;
    int inherit(Fd fd);
    std::vector<Fd> m_fds;
    Fd m_landlock;
    Fd m_host; // 宿主自己的 pidfd
    QString m_program;
    QStringList m_args;
    bool m_scoped = false;
    int m_memoryMB = 0;
};

bool available(QString* why = nullptr);
bool managed(); // 有 systemd 用户管理器，内存、CPU 和任务数由内核按整个沙箱限制
bool systemOwned(const QString& path); // 文件和它的各级目录都归 root，别人改不了
void setBubblewrap(const QString& path); // 测试用：模拟缺少 bubblewrap
// 整个进程树占的内存。own 不计程序文件，共享内存按进程均摊。没有映射进来的 memfd 算不到。
qint64 treeMemory(qint64 pid, bool own = false);

}
