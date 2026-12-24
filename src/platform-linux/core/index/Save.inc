    if (m_local->unreadableSnapshot) {
        QFile previous(path);
        const auto state = posix::openForLoad(previous);
        if (state == posix::Read::Unknown || (state == posix::Read::Opened && !posix::owned(previous.handle())))
            return Save::Skipped;
        m_local->unreadableSnapshot = false;
    }
    if (!m_local->stable || m_local->lock.fd < 0 || state() != State::Ready)
#include "index/shared/Save_WriteSnapshot.inc"
    m_mover = std::jthread([this, to = posix::dataPath(folder)](std::stop_token stop) {
#include "index/shared/Save_MoveFiles.inc"
    if (from == to)
#include "index/shared/Save_SameLocation.inc"
    posix::Fd newLock(posix::storage(to));
    if (newLock.fd < 0) return systemError(errno ? errno : EACCES);
#include "index/shared/Save_CopyIndex.inc"
        error = systemError(EIO);
#include "index/shared/Save_CancelMove.inc"
        error = systemError(EBADMSG);
#include "index/shared/Save_CommitMove.inc"
    std::swap(m_local->lock.fd, newLock.fd);
#include "index/shared/Save_SetLocation.inc"
