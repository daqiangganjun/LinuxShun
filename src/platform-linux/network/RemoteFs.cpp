#include "RemoteFs.h"
#include "Login.h"
#include "Mounted.h"
#include "PosixPath.h"
#include "ShareLister.h"
#include "Unc.h"
#include "Unsupported.h"
#include "WebDav.h"

#include <QUrl>

#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <sys/stat.h>

namespace ws::net {
using namespace Qt::StringLiterals;

namespace {
auto& transports()
{
    static auto* const all = new std::array<std::atomic<std::shared_ptr<Transport>>, 2>; // 退出时仍可能有线程在用
    return *all;
}

std::shared_ptr<Transport> of(std::wstring_view path)
{
    const auto kind = webdav::isWebDavPath(path) ? Kind::Dav : Kind::Smb;
    auto found = transport(kind);
    if (!found) unsupported(kind == Kind::Dav ? "WebDAV transport" : "SMB transport");
    return found;
}

unsigned long failure(int error)
{
    switch (error) {
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: return ERROR_ACCESS_DENIED;
    case ENOTCONN: case ECONNRESET: case ECONNABORTED: case ESHUTDOWN: case ESTALE: return ERROR_NETNAME_DELETED;
    case ETIMEDOUT: return ERROR_SEM_TIMEOUT;
    default: return ERROR_BAD_NETPATH; // EIO、EHOSTDOWN 等：挂载还在，服务器没有应答
    }
}
Item itemOf(const struct stat& info)
{
    const bool folder = S_ISDIR(info.st_mode);
    return {{}, folder ? FILE_ATTRIBUTE_DIRECTORY : 0, folder ? 0 : std::uint64_t(info.st_size),
        (info.st_mtim.tv_sec + 11644473600LL) * 10000000LL + info.st_mtim.tv_nsec / 100, 0};
}

// 已挂载的网络目录里的文件。会阻塞，由调用方限时。
unsigned long mountedStat(std::wstring_view path, Item& item)
{
    if (mounted::detached(path)) return ERROR_BAD_NETPATH;
    struct stat info {};
    if (::stat(posix::native(path), &info)) return failure(errno);
    item = itemOf(info);
    return 0;
}

unsigned long mountedRead(std::wstring_view path, const std::function<bool(const Item&)>& opened,
    const std::function<bool(std::string_view)>& data)
{
    if (mounted::detached(path)) return ERROR_BAD_NETPATH;
    const posix::Fd file(::open(posix::native(path), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat info {};
    if (file.fd < 0 || ::fstat(file.fd, &info)) return failure(errno);
    if (!S_ISREG(info.st_mode)) return ERROR_PATH_NOT_FOUND;
    if (!opened(itemOf(info))) return 0;
    std::vector<char> buffer(std::size_t {1} << 20);
    for (;;) {
        const auto got = ::read(file.fd, buffer.data(), buffer.size());
        if (got < 0) return failure(errno);
        if (got == 0 || !data({buffer.data(), std::size_t(got)})) return 0;
    }
}

QString lowerServer(std::wstring_view server)
{
    return QString::fromWCharArray(server.data(), qsizetype(server.size())).toLower();
}

struct Logins {
    std::mutex mutex;
    std::shared_ptr<LoginStore> store;
    std::set<QString> locked;
    std::map<QString, std::optional<Login>> known; // 空值：密钥服务里没有
};
Logins& logins()
{
    static auto* const all = new Logins;
    return *all;
}
}

void setTransport(Kind kind, std::shared_ptr<Transport> transport) { transports()[int(kind)].store(std::move(transport)); }
std::shared_ptr<Transport> transport(Kind kind) { return transports()[int(kind)].load(); }
bool available(Kind kind)
{
    const auto found = transport(kind);
    return found && found->available();
}

unsigned long list(std::wstring_view path, std::vector<Item>& items, const Cancelled& cancelled)
{
    items.clear();
    const auto t = of(path);
    return t ? t->list(std::wstring(path), items, cancelled) : ERROR_DEV_NOT_EXIST;
}

unsigned long stat(std::wstring_view path, Item& item, const Cancelled& cancelled)
{
    if (path.starts_with(L'/')) return mountedStat(path, item);
    const auto t = of(path);
    return t ? t->stat(std::wstring(path), item, cancelled) : ERROR_DEV_NOT_EXIST;
}

unsigned long read(std::wstring_view path, const std::function<bool(const Item&)>& opened,
    const std::function<bool(std::string_view)>& data)
{
    if (path.starts_with(L'/')) return mountedRead(path, opened, data);
    const auto t = of(path);
    return t ? t->read(std::wstring(path), opened, data) : ERROR_DEV_NOT_EXIST;
}

unsigned long shares(std::wstring_view host, std::vector<std::wstring>& names)
{
    names.clear();
    const auto t = transport(Kind::Smb);
    return t ? t->shares(std::wstring(host), names) : ERROR_DEV_NOT_EXIST;
}

bool isRemote(const QString& path) { return unc::isUnc(path.toStdWString()); }

bool signInRefused(std::wstring_view host)
{
    // 任何能登录的账号都能列出共享。IPC$ 不行：登录成功后查看它也是 EACCES。
    std::vector<std::wstring> ignored;
    const auto error = shares(host, ignored);
    return error == ERROR_ACCESS_DENIED || error == ERROR_LOGON_FAILURE;
}

unsigned long checkLogin(std::wstring_view path)
{
    const auto error = share::openRoot(path);
    return error == ERROR_ACCESS_DENIED && share::smbPath(path) && signInRefused(unc::host(path)) ? ERROR_LOGON_FAILURE : error;
}

std::pair<std::wstring, std::uint16_t> smbAddress(std::wstring_view host)
{
    if (const auto colon = host.rfind(L':'); colon != host.npos && host.find(L':') == colon) {
        bool ok = false;
        const auto port = QString::fromWCharArray(host.data() + colon + 1, qsizetype(host.size() - colon - 1)).toUShort(&ok);
        if (ok && port) return {std::wstring(host.substr(0, colon)), port};
    }
    return {std::wstring(host), 445};
}

std::wstring fromSmbUrl(std::wstring_view text)
{
    const QUrl url(QString::fromWCharArray(text.data(), qsizetype(text.size())).trimmed());
    if (url.scheme() != u"smb"_s && url.scheme() != u"cifs"_s) return {};
    const auto host = url.host(QUrl::FullyDecoded);
    if (!url.isValid() || host.isEmpty() || host.contains(u':')) return {};
    auto path = url.path(QUrl::FullyDecoded);
    path.replace(u'/', u'\\');
    const auto port = url.port(445);
    return (u"\\\\"_s + host + (port == 445 ? QString() : u':' + QString::number(port)) + path).toStdWString();
}

bool hasPassword(std::wstring_view text)
{
    return !QUrl(QString::fromWCharArray(text.data(), qsizetype(text.size())).trimmed()).password().isEmpty();
}

QUrl urlOf(std::wstring_view path)
{
    if (const auto dav = webdav::urlOf(path); !dav.empty()) return QUrl(QString::fromStdWString(dav));
    if (!unc::isUnc(path)) return {};
    const auto [host, port] = smbAddress(unc::host(path));
    QUrl url;
    url.setScheme(u"smb"_s);
    url.setHost(QString::fromStdWString(host));
    if (port != 445) url.setPort(port);
    auto rest = QString::fromStdWString(std::wstring(path.substr(2 + unc::host(path).size())));
    rest.replace(u'\\', u'/');
    url.setPath(rest, QUrl::DecodedMode);
    return url;
}

QString addressOf(const QString& path)
{
    if (!isRemote(path)) return path;
    const QUrl url = urlOf(path.toStdWString());
    return url.isEmpty() ? path : url.toString();
}

namespace {
std::atomic<std::shared_ptr<std::function<bool()>>> meteredProbe;
}
void setMeteredProbe(std::function<bool()> probe)
{
    meteredProbe.store(probe ? std::make_shared<std::function<bool()>>(std::move(probe)) : nullptr);
}
bool metered()
{
    const auto probe = meteredProbe.load();
    return probe && (*probe)();
}

void setLoginStore(std::shared_ptr<LoginStore> store)
{
    std::lock_guard lock(logins().mutex);
    logins().store = std::move(store);
}

std::shared_ptr<LoginStore> loginStore()
{
    std::lock_guard lock(logins().mutex);
    return logins().store;
}

std::optional<Login> login(std::wstring_view server)
{
    auto& all = logins();
    const auto key = lowerServer(server);
    std::shared_ptr<LoginStore> store;
    {
        std::lock_guard lock(all.mutex);
        if (const auto it = all.known.find(key); it != all.known.end()) return it->second;
        store = all.store;
    }
    if (!store) return {};
    Login found;
    const auto result = store->load(key, found);
    std::lock_guard lock(all.mutex);
    if (const auto it = all.known.find(key); it != all.known.end()) return it->second; // 用户刚登录过
    if (result.status == LoginStore::Status::Locked) all.locked.insert(key);
    else all.locked.erase(key);
    if (result.status == LoginStore::Status::Done) return all.known[key] = std::move(found);
    if (result.status == LoginStore::Status::Missing) all.known[key] = std::nullopt;
    return {}; // 锁定或暂不可用：下次再问
}

bool loginLocked(std::wstring_view server)
{
    std::lock_guard lock(logins().mutex);
    return logins().locked.contains(lowerServer(server));
}

void useLogin(std::wstring_view server, const Login& login)
{
    {
        std::lock_guard lock(logins().mutex);
        logins().known[lowerServer(server)] = login;
        logins().locked.erase(lowerServer(server));
    }
    for (auto& t : transports())
        if (const auto found = t.load()) found->loginChanged(std::wstring(server));
}

void forgetLogin(std::wstring_view server)
{
    {
        std::lock_guard lock(logins().mutex);
        logins().known.erase(lowerServer(server));
    }
    for (auto& t : transports())
        if (const auto found = t.load()) found->loginChanged(std::wstring(server));
}

void retryLogins()
{
    std::lock_guard lock(logins().mutex);
    std::erase_if(logins().known, [](const auto& entry) { return !entry.second; });
}
}
