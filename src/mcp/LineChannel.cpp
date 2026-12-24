#include "LineChannel.h"

#include "Pipe.h"

#include <vector>
#ifdef __linux__
#include "Socket.h"
#endif

namespace ws::pipe {

LineChannel::LineChannel(HANDLE handle, Callbacks callbacks)
    : m_handle(handle)
#ifdef __linux__
    , m_event(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK))
#else
    , m_stopEvent(::CreateEventW(nullptr, TRUE, FALSE, nullptr))
    , m_queueEvent(::CreateEventW(nullptr, FALSE, FALSE, nullptr))
#endif
    , m_callbacks(std::move(callbacks))
{
}

LineChannel::~LineChannel()
{
#ifdef __linux__
    ::close(socketFd(m_handle));
    if (m_event >= 0) ::close(m_event);
#else
    if (m_handle != INVALID_HANDLE_VALUE && m_handle != nullptr)
        ::CloseHandle(m_handle);
    ::CloseHandle(m_stopEvent);
    ::CloseHandle(m_queueEvent);
#endif
}

void LineChannel::run()
{
#ifdef _WIN32
    OVERLAPPED readOverlapped {};
    readOverlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    OVERLAPPED writeOverlapped {};
    writeOverlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
    std::vector<char> chunk(64 * 1024);
    QByteArray pending; // read, not yet a whole line
    QByteArray writing; // the line being written
    bool readPending = false;
    bool writePending = false;
    bool broken = false;

    bool first = true;
    const auto handleRead = [&](DWORD got) {
        pending.append(chunk.data(), static_cast<qsizetype>(got));
        if (first) {
            first = false;
            if (m_callbacks.firstData)
                m_callbacks.firstData();
        }
        qsizetype at = 0;
        while ((at = pending.indexOf('\n')) >= 0) {
#ifdef __linux__
            if (size_t(at) > kMaxLineBytes) { broken = true; break; }
#endif
            QByteArray line = pending.left(at);
            if (line.endsWith('\r'))
                line.chop(1);
            pending.remove(0, at + 1);
            if (m_callbacks.line && !line.isEmpty())
                m_callbacks.line(std::move(line));
        }
        if (static_cast<std::size_t>(pending.size()) > kMaxLineBytes)
            broken = true; // a line that never ends
    };

#ifdef __linux__
    const int fd = socketFd(m_handle);
    while (!broken && m_event >= 0) {
        {
            std::lock_guard lock(m_mutex);
            if (m_ended) break;
            if (writing.isEmpty() && !m_queue.empty()) {
                writing = std::move(m_queue.front());
                m_queue.pop_front();
            }
        }
        pollfd set[] = {{fd, short(POLLIN | (writing.isEmpty() ? 0 : POLLOUT)),0},{m_event,POLLIN,0}};
        if (::poll(set,2,-1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (set[1].revents) {
            eventfd_t count;
            eventfd_read(m_event,&count);
        }
        if (set[0].revents & POLLIN) {
            auto n = ::recv(fd,chunk.data(),chunk.size(),0);
            if (n > 0) handleRead(n);
            else if (!n || (errno != EAGAIN && errno != EINTR)) break;
        }
        if (set[0].revents & POLLOUT) {
            auto n = ::send(fd,writing.constData(),writing.size(),MSG_NOSIGNAL);
            if (n > 0) writing.remove(0,n);
            else if (!n || (errno != EAGAIN && errno != EINTR)) break;
        }
        if (set[0].revents & (POLLERR|POLLNVAL|POLLHUP)) break;
    }
#else
    while (!broken) {
        if (!readPending) {
            ::ResetEvent(readOverlapped.hEvent);
            DWORD got = 0;
            if (::ReadFile(m_handle, chunk.data(), static_cast<DWORD>(chunk.size()), &got, &readOverlapped)) {
                if (got == 0) {
                    broken = true;
                    break;
                }
                handleRead(got);
                continue;
            }
            if (::GetLastError() != ERROR_IO_PENDING) {
                broken = true;
                break; // closed or broken
            }
            readPending = true;
        }
        if (!writePending) {
            if (writing.isEmpty()) {
                const std::lock_guard lock(m_mutex);
                if (!m_queue.empty()) {
                    writing = std::move(m_queue.front());
                    m_queue.pop_front();
                }
            }
            if (!writing.isEmpty()) {
                ::ResetEvent(writeOverlapped.hEvent);
                DWORD put = 0;
                if (::WriteFile(m_handle, writing.constData(), static_cast<DWORD>(writing.size()), &put, &writeOverlapped)) {
                    writing.clear();
                    continue; // the next line, if any
                }
                if (::GetLastError() != ERROR_IO_PENDING) {
                    broken = true;
                    break;
                }
                writePending = true;
            }
        }
        // Stop, the read, and either the write in flight or a line queued.
        const HANDLE events[] = {m_stopEvent, readOverlapped.hEvent, writePending ? writeOverlapped.hEvent : m_queueEvent};
        const DWORD which = ::WaitForMultipleObjects(3, events, FALSE, INFINITE);
        if (which == WAIT_OBJECT_0 + 1) {
            DWORD got = 0;
            readPending = false;
            if (!::GetOverlappedResult(m_handle, &readOverlapped, &got, FALSE) || got == 0) {
                broken = true;
                break;
            }
            handleRead(got);
        } else if (which == WAIT_OBJECT_0 + 2) {
            if (writePending) {
                DWORD put = 0;
                writePending = false;
                if (!::GetOverlappedResult(m_handle, &writeOverlapped, &put, FALSE)) {
                    broken = true;
                    break;
                }
                writing.clear();
            }
            // else the queue has a line: the loop picks it up
        } else {
            break; // stop(), or a wait failure
        }
    }

    ::CancelIoEx(m_handle, nullptr);
    DWORD unused = 0;
    if (readPending)
        ::GetOverlappedResult(m_handle, &readOverlapped, &unused, TRUE);
    if (writePending)
        ::GetOverlappedResult(m_handle, &writeOverlapped, &unused, TRUE);
    // A named-pipe flush waits for the peer to read every buffered byte.
    // stop() must also return when that peer is hung or no longer reading.
    ::CloseHandle(readOverlapped.hEvent);
    ::CloseHandle(writeOverlapped.hEvent);
#endif
    const std::lock_guard lock(m_mutex);
    m_ended = true;
    m_broken = broken;
    m_queue.clear();
}

void LineChannel::send(QByteArray line)
{
    {
        const std::lock_guard lock(m_mutex);
        if (m_ended)
            return;
#ifdef __linux__
        if (m_queue.size() >= 128) { m_ended = true; eventfd_write(m_event,1); return; }
#endif
        m_queue.push_back(std::move(line));
    }
#ifdef __linux__
    eventfd_write(m_event,1);
#else
    ::SetEvent(m_queueEvent);
#endif
}

void LineChannel::stop()
{
#ifdef __linux__
    std::lock_guard lock(m_mutex);
    m_ended = true;
    eventfd_write(m_event,1);
#else
    ::SetEvent(m_stopEvent);
#endif
}

} // namespace ws::pipe
