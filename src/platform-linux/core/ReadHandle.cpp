#include "ReadHandle.h"
#include <cstring>

namespace ws::posix {
Input::Input(std::wstring_view path, const Cancel& cancelled) : m_lane(ioLane(path))
{
    auto opened = bounded([bytes = native(path)] {
        const int value = openRegular(bytes);
        const int error = value < 0 ? errno : 0;
        return std::pair(std::make_shared<Fd>(value), error);
    }, cancelled, std::chrono::seconds(4), m_lane);
    if (opened) {
        m_owner = std::move(opened->first);
        fd = m_owner->fd;
        if (fd < 0) errno = opened->second;
    } else errno = ETIMEDOUT;
}

bool Input::stat(struct stat& info, const Cancel& cancelled) const
{
    if (fd < 0) return false;
    auto result = bounded([file = m_owner] {
        struct stat st {};
        return std::pair(::fstat(file->fd, &st), st);
    }, cancelled, std::chrono::seconds(4), m_lane);
    if (!result || result->first) {
        errno = result ? EIO : ETIMEDOUT;
        return false;
    }
    info = result->second;
    return true;
}

ssize_t Input::read(char* bytes, std::size_t count, const Cancel& cancelled) const
{
    if (fd < 0) return -1;
    const auto result = bounded([file = m_owner, count] {
        QByteArray data(count, Qt::Uninitialized);
        ssize_t n;
        do { n = ::read(file->fd, data.data(), count); } while (n < 0 && errno == EINTR);
        data.truncate(std::max<ssize_t>(0, n));
        return std::pair(n, std::move(data));
    }, cancelled, std::chrono::seconds(4), m_lane);
    if (!result || result->first < 0) {
        errno = result ? EIO : ETIMEDOUT;
        return -1;
    }
    if (result->first) std::memcpy(bytes, result->second.constData(), result->first);
    return result->first;
}
}
