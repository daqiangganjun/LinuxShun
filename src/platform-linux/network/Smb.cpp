#include "Smb.h"
#include "Login.h"
#include "SmbProtocol.h"
#include "Unc.h"

#include <QCoreApplication>
#include <QFile>
#include <QUrl>

#include <condition_variable>
#include <dlfcn.h>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>

extern char** environ;

namespace ws::net {
using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace smb;

namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kIdle = 30s; // 空闲连接保留多久
constexpr int kPollMs = 50;

std::wstring keyOf(std::wstring_view host)
{
    return QString::fromWCharArray(host.data(), qsizetype(host.size())).toLower().toStdWString();
}

// 一个连接进程。同一时刻只有一个线程使用。
class Connection {
public:
    ~Connection()
    {
        if (m_fd >= 0) ::close(m_fd);
        if (m_pid <= 0) return;
        ::kill(m_pid, SIGKILL); // 可能正等着服务器
        while (::waitpid(m_pid, nullptr, 0) < 0 && errno == EINTR) {}
    }
    bool start(const QString& program, const QByteArray& library, const std::optional<Login>& login)
    {
        int ends[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends)) return false;
        m_fd = ends[0];
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, ends[1], STDIN_FILENO);
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
        const auto path = QFile::encodeName(program);
        char* const arguments[] {const_cast<char*>(path.constData()), nullptr};
        const int error = ::posix_spawn(&m_pid, path.constData(), &actions, nullptr, arguments, environ);
        posix_spawn_file_actions_destroy(&actions);
        ::close(ends[1]);
        if (error) {
            m_pid = 0;
            qWarning("Cannot start the SMB helper (errno %d)", error);
            return false;
        }
        unsigned long result = ERROR_GEN_FAILURE;
        return post(m_fd, quint8(Ask::Open), library, login.has_value(), login ? login->user : QString(), login ? login->password : QString())
            && receive({}, {}, result) && !result;
    }
    int fd() const { return m_fd; }

    // 收到 Done 为止。返回 false：连接进程没了，或调用方不等了（gaveUp）。
    bool receive(const std::function<bool(Tell, QDataStream&)>& each, const Cancelled& cancelled, unsigned long& result)
    {
        for (;;) {
            quint32 size = 0;
            if (!take(reinterpret_cast<char*>(&size), sizeof size, cancelled) || size > kLargest) return false;
            QByteArray body(size, Qt::Uninitialized);
            if (!take(body.data(), size, cancelled)) return false;
            QDataStream in(body);
            quint8 kind = 0;
            in >> kind;
            if (Tell(kind) == Tell::Done) {
                quint32 error = 0;
                in >> error;
                result = error;
                return in.status() == QDataStream::Ok;
            }
            if (each && !each(Tell(kind), in)) {
                gaveUp = true;
                return false;
            }
        }
    }

    bool gaveUp = false;
    std::uint64_t generation = 0;
    Clock::time_point idleSince {};

private:
    bool take(char* to, std::size_t size, const Cancelled& cancelled)
    {
        while (size > 0) {
            if (cancelled && cancelled()) {
                gaveUp = true;
                return false;
            }
            pollfd ready {m_fd, POLLIN, 0};
            if (::poll(&ready, 1, kPollMs) <= 0) continue;
            const auto got = ::recv(m_fd, to, size, 0);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) return false;
            to += got;
            size -= std::size_t(got);
        }
        return true;
    }

    int m_fd = -1;
    pid_t m_pid = 0;
};

class Smb final : public Transport {
public:
    Smb(const QString& helper, const char* library) : m_helper(helper), m_library(library)
    {
        if (void* const handle = ::dlopen(library, RTLD_LAZY | RTLD_LOCAL)) {
            m_available = ::dlsym(handle, "smbc_getFunctionReaddirPlus2") != nullptr;
            ::dlclose(handle);
        }
        if (!m_available) qInfo("SMB shares are off: no usable %s", library);
    }
    ~Smb() override
    {
        m_janitor.request_stop();
        m_cv.notify_all();
    }
    bool available() const override { return m_available; }

    unsigned long list(const std::wstring& path, std::vector<Item>& items, const Cancelled& cancelled) override
    {
        return run(path, Ask::List, [&](Tell kind, QDataStream& in) { return takeItems(kind, in, items); }, cancelled, [&] { items.clear(); });
    }
    unsigned long stat(const std::wstring& path, Item& item, const Cancelled& cancelled) override
    {
        return run(path, Ask::Stat, [&](Tell, QDataStream& in) { item = headOf(in); return true; }, cancelled);
    }
    unsigned long read(const std::wstring& path, const std::function<bool(const Item&)>& opened,
        const std::function<bool(std::string_view)>& data) override
    {
        bool wanted = true, begun = false;
        const auto error = run(path, Ask::Read, [&](Tell kind, QDataStream& in) {
            begun = true;
            if (kind == Tell::Head) return wanted = opened(headOf(in));
            QByteArray part;
            in >> part;
            return wanted = data({part.constData(), std::size_t(part.size())});
        }, {}, {}, &begun);
        return wanted ? error : 0; // 调用方不要后面的了
    }
    unsigned long shares(const std::wstring& host, std::vector<std::wstring>& names) override
    {
        std::vector<Item> items;
        const auto error = run(L"\\\\" + host + L"\\", Ask::Shares, [&](Tell kind, QDataStream& in) { return takeItems(kind, in, items); }, {},
            [&] { items.clear(); });
        for (auto& item : items) names.push_back(std::move(item.name));
        return error;
    }
    unsigned long follow(const std::wstring& path, ChangeWatcher::Tell tell, std::stop_token stop, const std::function<void()>& started,
        const std::function<void(std::vector<FsChange>&&)>& changed) override
    {
        if (!m_available) return ERROR_DEV_NOT_EXIST;
        Connection connection;
        unsigned long error = ERROR_NETNAME_DELETED;
        if (!connection.start(program(), m_library, login(unc::host(path)))
            || !post(connection.fd(), quint8(Ask::Follow), urlOf(path).toEncoded(QUrl::FullyEncoded), isShare(path), tell == ChangeWatcher::Tell::Writes))
            return error;
        connection.receive([&](Tell kind, QDataStream& in) {
            if (kind == Tell::Started) started();
            if (kind != Tell::Changes) return true;
            quint32 count = 0;
            QByteArray batch;
            in >> count >> batch;
            QDataStream each(batch);
            std::vector<FsChange> changes;
            for (quint32 i = 0; i < count; ++i) {
                quint32 action = 0;
                QByteArray raw;
                each >> action >> raw;
                using Kind = FsChange::Kind;
                static constexpr Kind kinds[] {Kind::Added, Kind::Removed, Kind::Modified, Kind::RenamedFrom, Kind::RenamedTo}; // SMBC_NOTIFY_ACTION_*
                if (action < 1 || action > std::size(kinds)) continue;
                auto name = QString::fromUtf8(raw);
                name.replace(u'/', u'\\');
                changes.push_back({kinds[action - 1], path + L'\\' + name.toStdWString()});
            }
            if (!changes.empty()) changed(std::move(changes));
            return true;
        }, [&] { return stop.stop_requested(); }, error);
        return error;
    }
    void loginChanged(const std::wstring& host) override
    {
        std::lock_guard lock(m_mutex);
        const auto key = keyOf(host);
        ++m_generation[key]; // 使用中的连接还回来时也不再保留
        m_idle.erase(key);
    }

private:
    static bool isShare(std::wstring_view path) { return unc::shareRoot(path).size() == path.size(); }
    static Item headOf(QDataStream& in)
    {
        bool folder = false;
        quint64 size = 0;
        qint64 written = 0;
        in >> folder >> size >> written;
        return {{}, folder ? FILE_ATTRIBUTE_DIRECTORY : 0, size, written, 0};
    }
    static bool takeItems(Tell kind, QDataStream& in, std::vector<Item>& items)
    {
        if (kind != Tell::Items) return true;
        quint32 count = 0;
        QByteArray batch;
        in >> count >> batch;
        QDataStream each(batch);
        for (quint32 i = 0; i < count && each.status() == QDataStream::Ok; ++i) {
            QByteArray name;
            quint32 attributes = 0;
            quint64 size = 0;
            qint64 written = 0, created = 0;
            each >> name >> attributes >> size >> written >> created;
            items.push_back({QString::fromUtf8(name).toStdWString(), attributes, size, written, created});
        }
        return true;
    }
    QString program() const { return m_helper.isEmpty() ? QCoreApplication::applicationDirPath() + u"/LinuxShunSmb"_s : m_helper; }

    // restart：换新连接重试前清掉收到一半的内容。begun 为真表示内容已经交出去，不能重来。
    unsigned long run(const std::wstring& path, Ask ask, const std::function<bool(Tell, QDataStream&)>& each, const Cancelled& cancelled,
        const std::function<void()>& restart = {}, const bool* begun = nullptr)
    {
        if (!m_available) return ERROR_DEV_NOT_EXIST;
        const auto host = keyOf(unc::host(path));
        const auto url = urlOf(path).toEncoded(QUrl::FullyEncoded);
        for (int attempt = 0;; ++attempt) {
            std::unique_ptr<Connection> connection;
            std::uint64_t generation = 0;
            {
                std::lock_guard lock(m_mutex);
                generation = m_generation[host];
                if (auto& idle = m_idle[host]; !idle.empty()) {
                    connection = std::move(idle.back());
                    idle.pop_back();
                }
            }
            const bool reused = bool(connection);
            if (!connection) {
                connection = std::make_unique<Connection>();
                if (!connection->start(program(), m_library, login(host))) return ERROR_DEV_NOT_EXIST;
                connection->generation = generation;
            }
            unsigned long error = ERROR_NETNAME_DELETED;
            if (post(connection->fd(), quint8(ask), url, isShare(path)) && connection->receive(each, cancelled, error)) {
                // 空闲的连接可能已被服务器断开，换新的再试一次。
                if (reused && attempt == 0 && (error == ERROR_NETNAME_DELETED || error == ERROR_UNEXP_NET_ERR || error == ERROR_GEN_FAILURE)
                    && !(begun && *begun)) {
                    if (restart) restart();
                    continue;
                }
                keep(host, std::move(connection));
                return error;
            }
            if (connection->gaveUp) return ERROR_CANCELLED;
            if (reused && attempt < 3 && !(begun && *begun)) { // 进程空闲到期退出了
                if (restart) restart();
                continue;
            }
            return ERROR_NETNAME_DELETED;
        }
    }

    void keep(const std::wstring& host, std::unique_ptr<Connection> connection)
    {
        std::vector<std::unique_ptr<Connection>> dropped;
        std::lock_guard lock(m_mutex);
        if (connection->generation != m_generation[host]) {
            dropped.push_back(std::move(connection));
            return;
        }
        connection->idleSince = Clock::now();
        m_idle[host].push_back(std::move(connection));
        if (!m_janitor.joinable()) m_janitor = std::jthread([this](std::stop_token stop) { tidy(stop); });
        m_cv.notify_all();
    }
    void tidy(std::stop_token stop)
    {
        std::unique_lock lock(m_mutex);
        while (!stop.stop_requested()) {
            const bool any = std::ranges::any_of(m_idle, [](const auto& entry) { return !entry.second.empty(); });
            if (any) m_cv.wait_for(lock, stop, 5s, [] { return false; });
            else m_cv.wait(lock, stop, [&] { return std::ranges::any_of(m_idle, [](const auto& entry) { return !entry.second.empty(); }); });
            const auto now = Clock::now();
            for (auto& [host, idle] : m_idle) std::erase_if(idle, [&](const auto& c) { return now - c->idleSince > kIdle; });
        }
    }

    const QString m_helper;
    const QByteArray m_library;
    bool m_available = false;
    std::mutex m_mutex;
    std::condition_variable_any m_cv;
    std::map<std::wstring, std::vector<std::unique_ptr<Connection>>> m_idle;
    std::map<std::wstring, std::uint64_t> m_generation;
    std::jthread m_janitor; // 最后声明：先于上面的成员结束
};
}

std::shared_ptr<Transport> makeSmb(const QString& helper, const char* library) { return std::make_shared<Smb>(helper, library); }
}
