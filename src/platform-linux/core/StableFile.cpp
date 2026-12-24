#include <sys/file.h>
#include "StableFile.h"
#include <QDir>
#include <QFileInfo>
#include <QThread>
#include <sys/stat.h>

namespace ws::posix {
QString dataPath(const QString& file)
{
    if (file.isEmpty()) return {};
    QFileInfo info(file);
    auto parent = info.absolutePath();
    QString tail = info.fileName();
    while (true) {
        auto real = QFileInfo(parent).canonicalFilePath();
        if (!real.isEmpty()) return QDir(real).filePath(tail);
        if (parent == u"/") return {};
        auto up = QFileInfo(parent);
        tail = up.fileName() + u'/' + tail;
        parent = up.absolutePath();
    }
}

QByteArray identity(int fd)
{
    struct stat st {};
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 || st.st_uid != geteuid())
        return "unknown";
    return QByteArray::number(qulonglong(st.st_dev)) + '/' + QByteArray::number(qulonglong(st.st_ino)) + '/'
        + QByteArray::number(qlonglong(st.st_ctim.tv_sec)) + '/' + QByteArray::number(qlonglong(st.st_ctim.tv_nsec));
}

QByteArray identity(const QString& file)
{
    Fd fd(openRegular(native(dataPath(file))));
    if (fd.fd < 0 && errno == ENOENT) return {};
    return identity(fd.fd);
}

Output::Output(const QString& name, bool index) : target(dataPath(name)), labelled(index)
{
    previous = identity(target);
    setFileTemplate(target + QStringLiteral(".XXXXXX"));
}

bool Output::open(OpenMode)
{
    if (target.isEmpty() || previous == "unknown" || !safeTarget(target) ||
        (labelled && !previous.isEmpty() && !owned(target)))
        return false;
    return QTemporaryFile::open(QIODevice::ReadWrite) && !fchmod(handle(), 0600) && (!labelled || claim(handle()));
}

bool Output::commit()
{
    if (error() || !flush() || ::fsync(handle())) return false;
    const auto temp = fileName();
    if (temp.isEmpty()) return false;
    Fd existing(previous.isEmpty() ? -1 : openRegular(native(target)));
    if (!previous.isEmpty() && (existing.fd < 0 || flock(existing.fd, LOCK_EX | LOCK_NB))) return false;
    if (identity(temp) != identity(handle()) || previous != identity(target)
        || (!previous.isEmpty() && labelled && !owned(target))) {
        qWarning("Output identity changed, commit refused");
        return false;
    }
    if (renameat2(AT_FDCWD, native(temp), AT_FDCWD, native(target), previous.isEmpty() ? RENAME_NOREPLACE : 0))
        return false;
    setAutoRemove(false);
    close();
    Fd dir(openPath(native(QFileInfo(target).absolutePath()), O_RDONLY | O_DIRECTORY));
    if (dir.fd >= 0 && fsync(dir.fd)) qWarning("Directory flush failed (errno %d)", errno);
    return true;
}

void Persistence::loaded(const QFile& file, Read state)
{
    removed.clear();
    baseline = state == Read::Missing ? QByteArray{} : identity(file.handle());
    failed = state == Read::Unknown;
    if (failed) qWarning("Cannot load saved data, will retry");
}
void Persistence::retry(std::function<void()> attempt)
{
    if (!QThread::currentThread()->eventDispatcher()) return;
    if (!timer) {
        timer = std::make_unique<QTimer>();
        timer->setSingleShot(true);
        QObject::connect(timer.get(), &QTimer::timeout, timer.get(), std::move(attempt));
    }
    if (!timer->isActive()) timer->start(2000);
}
}
