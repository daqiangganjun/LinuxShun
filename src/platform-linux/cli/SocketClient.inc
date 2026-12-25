std::wstring userSid() { return std::to_wstring(geteuid()); }
std::wstring defaultName() { return L"LinuxShun.Mcp." + userSid(); }
std::wstring fullPath(std::wstring_view name) { return QString::fromUtf8(endpoint(name)).toStdWString(); }
LineClient::LineClient() = default;
LineClient::~LineClient() { close(); }

bool LineClient::connect(std::wstring_view name,DWORD timeoutMs,DWORD* error)
{
    close();
    auto fail = [error](int code) { if (error) *error = code; return false; };
    const auto path = endpoint(name);
    if (path.isEmpty()) return fail(EACCES);
    struct stat info{};
    if (lstat(path.constData(),&info)) return fail(errno);
    if (!S_ISSOCK(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 077)) return fail(EACCES);
    auto addr = address(path);
    int fd = socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd < 0) return fail(errno);
    auto guard = qScopeGuard([&]{ if (fd >= 0) ::close(fd); });
    if (::connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))) {
        if (errno != EINPROGRESS) return fail(errno == ECONNREFUSED ? ENOENT : errno);
        pollfd p{fd,POLLOUT,0};
        int code = 0;
        socklen_t n = sizeof(code);
        if (poll(&p,1,int(timeoutMs)) <= 0 || getsockopt(fd,SOL_SOCKET,SO_ERROR,&code,&n)) return fail(ETIMEDOUT);
        if (code) return fail(code);
    }
    ucred owner{};
    if (!peer(fd,owner) || (name == defaultName() && !sameImage(owner.pid,sibling(u"linuxshun"))))
        return fail(EACCES);
    m_fd = std::exchange(fd,-1);
    return true;
}
bool LineClient::connected() const noexcept { return m_fd >= 0; }
void LineClient::close()
{
    const auto fd = m_fd.exchange(-1);
    if (fd < 0) return;
    shutdown(fd,SHUT_RDWR);
    std::scoped_lock lock(m_readMutex,m_writeMutex);
    ::close(fd);
    m_buffer.clear();
    m_scanned = 0;
}
void LineClient::interrupt() noexcept
{
    if (const int fd = m_fd.load(); fd >= 0) shutdown(fd,SHUT_RDWR);
}
bool LineClient::write(std::string_view line)
{
    std::lock_guard lock(m_writeMutex);
    const int fd = m_fd;
    if (fd < 0) return false;
    while (!line.empty()) {
        auto n = send(fd,line.data(),line.size(),MSG_NOSIGNAL);
        if (n > 0) line.remove_prefix(n);
        else if (n < 0 && errno == EAGAIN) {
            pollfd p{fd,POLLOUT,0};
            if (poll(&p,1,5000) <= 0) return false;
        } else if (!n || errno != EINTR) return false;
    }
    return true;
}
DWORD LineClient::serverProcessId() const noexcept
{
    ucred cred{};
    return peer(m_fd,cred) ? cred.pid : 0;
}
