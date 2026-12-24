bool Server::start(DWORD* error)
{
    if (m_running) return true;
    const auto path = endpoint(m_name);
    auto fail = [error](int code) { if (error) *error = code; return false; };
    if (path.isEmpty()) return fail(EACCES);
    // 锁跨越 bind 至 unlink，只有锁持有者可清理上次崩溃留下的套接字。
    int lock = open((path+".lock").constData(), O_RDWR|O_CLOEXEC|O_CREAT|O_NOFOLLOW,0600);
    if (lock < 0) return fail(errno);
    auto release = qScopeGuard([&]{ if (lock >= 0) ::close(lock); });
    if (flock(lock,LOCK_EX|LOCK_NB)) return fail(EADDRINUSE);
    struct stat st{};
    if (!lstat(path.constData(),&st)) {
        if (st.st_uid != geteuid() || !S_ISSOCK(st.st_mode)) return fail(EACCES);
        if (unlink(path.constData())) return fail(errno);
    }
    int fd = socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if (fd < 0) return fail(errno);
    auto addr = address(path);
    if (bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) || chmod(path.constData(),0600) || listen(fd,32)) {
        int reason = errno;
        ::close(fd);
        return fail(reason);
    }
    m_listening = fd;
    m_lock = std::exchange(lock,-1);
    m_running = true;
    m_acceptor = std::thread([this]{ acceptLoop(); });
    return true;
}
void Server::stop()
{
    if (!m_running.exchange(false)) return;
    shutdown(m_listening,SHUT_RDWR);
    m_acceptor.join();
    ::close(std::exchange(m_listening,-1));
    const auto path = endpoint(m_name);
    if (!path.isEmpty()) unlink(path.constData());
    ::close(std::exchange(m_lock,-1));
    std::unique_lock lock(m_mutex);
    for (auto& [id,c] : m_connections) c->channel->stop();
    m_finished.wait(lock,[this]{ return m_connections.empty(); });
}
void Server::acceptLoop()
{
    while (m_running) {
        pollfd event{m_listening,POLLIN,0};
        if (poll(&event,1,-1) < 0 && errno == EINTR) continue;
        if (!m_running || !(event.revents & POLLIN)) return;
        const int fd = accept4(m_listening,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK);
        if (fd < 0) continue;
        ucred cred{};
        if (!peer(fd,cred)) { ::close(fd); continue; }
        std::lock_guard lock(m_mutex);
        if (!m_running || m_connections.size() >= 64) { ::close(fd); continue; }
        const auto id = m_nextId++;
        auto connection = std::make_shared<Connection>();
        connection->id = id;
        LineChannel::Callbacks callbacks;
        callbacks.firstData = [this,id,pid=cred.pid] {
            if (m_callbacks.identified) m_callbacks.identified(id,reinterpret_cast<HANDLE>(intptr_t(pid)));
        };
        callbacks.line = [this,id](QByteArray line) {
            if (m_callbacks.line) m_callbacks.line(id,std::move(line));
        };
        connection->channel = std::make_unique<LineChannel>(reinterpret_cast<HANDLE>(intptr_t(fd+1)),std::move(callbacks));
        m_connections.emplace(id,connection);
        try { std::thread([this,connection]{ serve(connection); }).detach(); }
        catch (const std::system_error&) { m_connections.erase(id); }
    }
}
