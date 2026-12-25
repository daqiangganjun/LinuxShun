// SMB 连接进程。libsmbclient 的全局状态不允许一个进程里同时有几个连接在工作，
// 请求发出后也无法取消，因此每个连接用一个进程，要停下时由主程序直接结束它。
#include "SmbProtocol.h"

#include <windows.h>

#include <QString>

#include <libsmbclient.h>

#include <algorithm>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <string_view>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <vector>

using namespace ws::net::smb;

namespace {
constexpr int kTimeoutMs = 20'000; // 单次请求。睡眠中的 NAS 磁盘转起来要几秒
constexpr int kIdleMs = 60'000; // 主程序异常退出或不再需要时自行结束
constexpr int kFollowCheckMs = 500;
constexpr int kChannel = STDIN_FILENO;

// 运行时加载，没有安装 libsmbclient 时其余功能不受影响。
#define SMB_FUNCTIONS(X) \
    X(smbc_new_context) X(smbc_init_context) X(smbc_free_context) X(smbc_setDebug) \
    X(smbc_setTimeout) X(smbc_setOptionUserData) X(smbc_getOptionUserData) X(smbc_setFunctionAuthDataWithContext) \
    X(smbc_setOptionDebugToStderr) X(smbc_setOptionNoAutoAnonymousLogin) X(smbc_getFunctionOpendir) \
    X(smbc_getFunctionReaddir) X(smbc_getFunctionReaddirPlus2) X(smbc_getFunctionClosedir) X(smbc_getFunctionStat) \
    X(smbc_getFunctionOpen) X(smbc_getFunctionRead) X(smbc_getFunctionClose) X(smbc_getFunctionFstat) X(smbc_getFunctionNotify)
struct Library {
#define SMB_MEMBER(name) decltype(&::name) name = nullptr;
    SMB_FUNCTIONS(SMB_MEMBER)
#undef SMB_MEMBER
    bool load(const char* file)
    {
        void* const handle = ::dlopen(file, RTLD_NOW | RTLD_LOCAL);
        if (!handle) return false;
#define SMB_LOAD(function) \
    if (!(function = reinterpret_cast<decltype(function)>(::dlsym(handle, #function)))) return false;
        SMB_FUNCTIONS(SMB_LOAD)
#undef SMB_LOAD
        return true;
    }
} lib;

SMBCCTX* context = nullptr;
bool signedIn = false;
QByteArray group, user, password;

template<class... Values> void tell(Tell kind, const Values&... values)
{
    if (!post(kChannel, quint8(kind), values...)) _exit(0); // 主程序不要了
}
void done(unsigned long error) { tell(Tell::Done, quint32(error)); }

std::int64_t ticks(const timespec& time)
{
    return time.tv_sec <= 0 ? 0 : (time.tv_sec + 11644473600LL) * 10000000LL + time.tv_nsec / 100;
}

// libsmbclient 只给出 errno。`share` 为共享本身：找不到时是没有这个共享，而不是缺少文件。
unsigned long failure(int error, bool share)
{
    switch (error) {
    case 0: return ERROR_GEN_FAILURE;
    case EPERM: return ERROR_LOGON_FAILURE; // 建立会话被拒绝
    case EACCES: return ERROR_ACCESS_DENIED;
    case ENODEV: return ERROR_BAD_NET_NAME;
    case ENOENT: return share ? ERROR_BAD_NET_NAME : ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EBUSY: case ETXTBSY: return ERROR_SHARING_VIOLATION;
    case ECONNREFUSED: return ERROR_CONNECTION_REFUSED;
    case EHOSTUNREACH: case EHOSTDOWN: return ERROR_HOST_UNREACHABLE;
    case ENETUNREACH: case ENETDOWN: return ERROR_NETWORK_UNREACHABLE;
    case ETIMEDOUT: case EAGAIN: return ERROR_SEM_TIMEOUT;
    case ECONNRESET: case ECONNABORTED: case EPIPE: case ENOTCONN: case ESHUTDOWN: return ERROR_NETNAME_DELETED;
    case EIO: return ERROR_UNEXP_NET_ERR;
    default: return ERROR_GEN_FAILURE;
    }
}


bool connectionLost(unsigned long error)
{
    return error && error != ERROR_ACCESS_DENIED && error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND
        && error != ERROR_SHARING_VIOLATION && error != ERROR_BAD_NET_NAME;
}

void put(char* to, int size, const QByteArray& value)
{
    if (size > 0) qstrncpy(to, value.constData(), size_t(size));
}
void authenticate(SMBCCTX*, const char*, const char*, char* g, int gs, char* u, int us, char* p, int ps)
{
    if (!group.isEmpty()) put(g, gs, group);
    put(u, us, user);
    put(p, ps, password);
}

SMBCCTX* open()
{
    if (context) return context;
    SMBCCTX* const made = lib.smbc_new_context();
    if (!made) return nullptr;
    lib.smbc_setDebug(made, 0);
    lib.smbc_setOptionDebugToStderr(made, 1);
    lib.smbc_setFunctionAuthDataWithContext(made, authenticate);
    lib.smbc_setTimeout(made, kTimeoutMs);
    // 给了账号就不改用匿名，否则密码错误会显示成没有权限。
    lib.smbc_setOptionNoAutoAnonymousLogin(made, signedIn);
    if (!lib.smbc_init_context(made)) {
        const int error = errno;
        lib.smbc_free_context(made, 1);
        errno = error;
        return nullptr;
    }
    return context = made;
}

unsigned long list(const QByteArray& url, bool share)
{
    SMBCCTX* const c = open();
    SMBCFILE* const dir = c ? lib.smbc_getFunctionOpendir(c)(c, url.constData()) : nullptr;
    if (!dir) return failure(errno, share);
    const auto next = lib.smbc_getFunctionReaddirPlus2(c);
    int error = 0, count = 0;
    QByteArray batch;
    const auto flush = [&] {
        if (count) tell(Tell::Items, quint32(count), batch);
        batch.clear();
        count = 0;
    };
    for (;;) {
        struct stat unused {};
        errno = 0;
        const libsmb_file_info* const info = next(c, dir, &unused);
        if (!info) { error = errno; break; }
        const std::string_view name(info->name ? info->name : "");
        if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != name.npos) continue;
        QDataStream out(&batch, QIODevice::Append);
        out << QByteArray::fromRawData(name.data(), qsizetype(name.size())) << quint32(info->attrs) << quint64(info->size)
            << qint64(ticks(info->mtime_ts)) << qint64(ticks(info->btime_ts));
        if (++count == 2000) flush();
    }
    flush();
    lib.smbc_getFunctionClosedir(c)(c, dir);
    return error ? failure(error, share) : 0;
}

void head(const struct stat& info)
{
    const bool folder = S_ISDIR(info.st_mode);
    tell(Tell::Head, folder, quint64(folder ? 0 : info.st_size), qint64(ticks(info.st_mtim)));
}

unsigned long read(const QByteArray& url)
{
    SMBCCTX* const c = open();
    SMBCFILE* const file = c ? lib.smbc_getFunctionOpen(c)(c, url.constData(), O_RDONLY, 0) : nullptr;
    if (!file) return failure(errno, false);
    struct stat info {};
    unsigned long error = lib.smbc_getFunctionFstat(c)(c, file, &info) ? failure(errno, false) : 0;
    if (!error) {
        head(info);
        std::vector<char> buffer(std::size_t {1} << 20);
        for (;;) {
            const ssize_t got = lib.smbc_getFunctionRead(c)(c, file, buffer.data(), buffer.size());
            if (got < 0) error = failure(errno, false);
            if (got <= 0) break;
            tell(Tell::Data, QByteArray::fromRawData(buffer.data(), got));
        }
    }
    lib.smbc_getFunctionClose(c)(c, file);
    return error;
}

unsigned long shares(const QByteArray& url)
{
    SMBCCTX* const c = open();
    SMBCFILE* const dir = c ? lib.smbc_getFunctionOpendir(c)(c, url.constData()) : nullptr;
    if (!dir) return failure(errno, false);
    QByteArray names;
    quint32 count = 0;
    QDataStream out(&names, QIODevice::WriteOnly);
    while (const smbc_dirent* const entry = lib.smbc_getFunctionReaddir(c)(c, dir)) {
        const QByteArray name(entry->name);
        if (entry->smbc_type != SMBC_FILE_SHARE || name.endsWith('$')) continue;
        out << name << quint32(0) << quint64(0) << qint64(0) << qint64(0);
        ++count;
    }
    lib.smbc_getFunctionClosedir(c)(c, dir);
    if (count) tell(Tell::Items, count, names);
    return 0;
}

unsigned long follow(const QByteArray& url, bool share, bool writes)
{
    SMBCCTX* const c = open();
    SMBCFILE* const dir = c ? lib.smbc_getFunctionOpendir(c)(c, url.constData()) : nullptr;
    if (!dir) return failure(errno, share);
    unsigned filter = SMBC_NOTIFY_CHANGE_FILE_NAME | SMBC_NOTIFY_CHANGE_DIR_NAME;
    if (writes) filter |= SMBC_NOTIFY_CHANGE_SIZE | SMBC_NOTIFY_CHANGE_LAST_WRITE;
    static bool told;
    told = false;
    errno = 0;
    const int result = lib.smbc_getFunctionNotify(c)(c, dir, 1, filter, kFollowCheckMs,
        [](const smbc_notify_callback_action* actions, size_t count, void*) {
            if (!std::exchange(told, true)) tell(Tell::Started); // 第一次回调说明服务器已接受监听
            QByteArray batch;
            QDataStream out(&batch, QIODevice::WriteOnly);
            for (size_t i = 0; i < count; ++i) out << quint32(actions[i].action) << QByteArray(actions[i].filename);
            if (count) tell(Tell::Changes, quint32(count), batch);
            pollfd channel {kChannel, POLLIN, 0};
            return ::poll(&channel, 1, 0) != 0 ? 1 : 0; // 主程序关闭了连接
        }, nullptr);
    const int error = errno;
    lib.smbc_getFunctionClosedir(c)(c, dir);
    return result ? failure(error, false) : 0;
}

bool receive(char* data, std::size_t size)
{
    while (size > 0) {
        pollfd channel {kChannel, POLLIN, 0};
        const int ready = ::poll(&channel, 1, kIdleMs);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) return false;
        const auto got = ::recv(kChannel, data, size, 0);
        if (got <= 0) return false;
        data += got;
        size -= std::size_t(got);
    }
    return true;
}
}

int main()
{
    // 内存里有密码：不留转储，别的进程也不能附加。
    const rlimit none {0, 0};
    ::setrlimit(RLIMIT_CORE, &none);
    ::prctl(PR_SET_DUMPABLE, 0);
    ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    int type = 0;
    socklen_t length = sizeof type;
    if (::getsockopt(kChannel, SOL_SOCKET, SO_TYPE, &type, &length) || type != SOCK_STREAM) return 2; // 只由主程序启动
    for (;;) {
        quint32 size = 0;
        if (!receive(reinterpret_cast<char*>(&size), sizeof size) || size > kLargest) return 0;
        QByteArray body(size, Qt::Uninitialized);
        if (!receive(body.data(), size)) return 0;
        QDataStream in(body);
        quint8 kind = 0;
        in >> kind;
        if (Ask(kind) == Ask::Open) {
            QByteArray library;
            QString name, secret;
            in >> library >> signedIn >> name >> secret;
            if (const auto slash = name.indexOf(u'\\'); slash > 0) { // "域\用户"
                group = name.left(slash).toUtf8();
                name = name.mid(slash + 1);
            }
            user = name.toUtf8();
            password = secret.toUtf8();
            done(lib.load(library.constData()) ? 0 : ERROR_DEV_NOT_EXIST);
            continue;
        }
        QByteArray url;
        bool share = false, writes = false;
        in >> url >> share;
        unsigned long error = 0;
        switch (Ask(kind)) {
        case Ask::List: error = list(url, share); break;
        case Ask::Stat: {
            SMBCCTX* const c = open();
            struct stat info {};
            if (!c || lib.smbc_getFunctionStat(c)(c, url.constData(), &info)) error = failure(errno, share);
            else head(info);
            break;
        }
        case Ask::Read: error = read(url); break;
        case Ask::Shares: error = shares(url); break;
        case Ask::Follow:
            in >> writes;
            error = follow(url, share, writes);
            break;
        default: return 2;
        }
        if (connectionLost(error) && context) lib.smbc_free_context(std::exchange(context, nullptr), 1);
        done(error);
    }
}
