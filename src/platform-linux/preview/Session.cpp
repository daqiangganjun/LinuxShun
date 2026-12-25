#include "Session.h"
#include <QFile>
#include <QDir>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ws::preview {
namespace {
struct Directory {
    int fd;
    ~Directory() { if (fd >= 0) close(fd); }
    bool enter(const char* name)
    {
        int next = openat(fd, name, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY);
        if (next < 0)
            return false;
        close(fd);
        fd = next;
        return true;
    }
};
}

bool prepareSession(const QString& path)
{
    if (!path.startsWith(u'/') || path == u"/" || QDir::cleanPath(path) != path)
        return false;
    const auto parts = QFile::encodeName(path).split('/');
    Directory current {open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
    for (qsizetype i = 1; i + 1 < parts.size(); ++i)
        if (!current.enter(parts[i].constData()))
            return false;
    struct stat parent {};
    if (fstat(current.fd, &parent) || parent.st_uid != geteuid() || (parent.st_mode & 0022))
        return false;
    const char* name = parts.last().constData();
    if (mkdirat(current.fd, name, 0700) || !current.enter(name))
        return false;
    // 先在新会话内独占创建所有可写根，再初始化 Qt。
    for (auto folder : {"linuxshun", "history", "cache", "config", "data", "run", "state", "tmp"})
        if (mkdirat(current.fd, folder, 0700))
            return false;
    QFile ini(path + QStringLiteral("/linuxshun/linuxshun.ini"));
    const QByteArray values("[Launcher]\nExplorerMenu=false\nUriProtocol=false\n");
    if (!ini.open(QIODevice::NewOnly | QIODevice::WriteOnly) || ini.write(values) != values.size() || !ini.flush())
        return false;
    auto dir = QFile::encodeName(path);
    for (const char* key : {"HOME", "APPDATA", "LOCALAPPDATA"})
        qputenv(key, dir);
    qputenv("CLAUDE_CONFIG_DIR", dir + "/claude");
    qputenv("TMPDIR", dir + "/tmp");
    qputenv("XDG_CONFIG_HOME", dir + "/config");
    qputenv("XDG_DATA_HOME", dir + "/data");
    qputenv("XDG_CACHE_HOME", dir + "/cache");
    qputenv("XDG_STATE_HOME", dir + "/state");
    if (qgetenv("QT_QPA_PLATFORM") == "offscreen") {
        qputenv("XDG_RUNTIME_DIR", dir + "/run");
        qunsetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
        qunsetenv("DBUS_SESSION_BUS_ADDRESS");
    }
    return true;
}
}
