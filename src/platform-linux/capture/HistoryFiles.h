#pragma once
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ws::capture {
inline bool historyName(const QString& id)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9]{1,20}\\z"));
    return pattern.match(id).hasMatch();
}

// 整轮操作都基于已核验的目录描述符，路径中途被换成符号链接也不会切换清理目标。
class HistoryRoot {
public:
    HistoryRoot(const QString& folder, bool create)
    {
        const QFileInfo info(folder);
        const auto absolute = info.absoluteFilePath();
        if (create && !info.exists() && !QDir().mkpath(absolute))
            return;
        if (QFileInfo(absolute).canonicalFilePath() != absolute)
            return;
        fd = ::open(QFile::encodeName(absolute), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        struct stat st{};
        if (fd < 0 || ::fstat(fd, &st) || st.st_uid != geteuid() || (st.st_mode & S_IWOTH))
            return;
        const auto root = dir();
        const QByteArray signature("LinuxShun capture history 1\n");
        QFile marker(root.filePath(QStringLiteral(".linuxshun-history")));
        if (create && root.isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
                marker.write(signature) != signature.size() || !marker.flush())
                return;
            marker.close();
        }
        const QFileInfo identity(marker);
        owned = !identity.isSymLink() && identity.isFile() && identity.ownerId() == geteuid()
            && marker.open(QIODevice::ReadOnly) && marker.read(64) == signature;
    }
    ~HistoryRoot() { if (fd >= 0) ::close(fd); }
    HistoryRoot(const HistoryRoot&) = delete;
    HistoryRoot& operator=(const HistoryRoot&) = delete;
    bool valid() const { return owned; }
    QDir dir() const { return QDir(QStringLiteral("/proc/self/fd/%1").arg(fd)); }
    bool publish(const QString& part, const QString& id) const
    {
        return owned && ::renameat2(fd, QFile::encodeName(part), fd, QFile::encodeName(id), RENAME_NOREPLACE) == 0;
    }
private:
    int fd = -1;
    bool owned = false;
};

inline bool validFrame(const QDir& folder, const QString& id)
{
    const QFileInfo info(folder.filePath(id));
    if (!info.isDir() || info.isSymLink() || info.ownerId() != geteuid())
        return false;
    const QDir frame(info.absoluteFilePath());
    QFile meta(frame.filePath(QStringLiteral("meta.json")));
    if (QFileInfo(meta).isSymLink() || !meta.open(QIODevice::ReadOnly))
        return false;
    const auto doc = QJsonDocument::fromJson(meta.read(65536)).object();
    const auto screens = doc.value(QStringLiteral("screens")).toArray();
    if (doc.value(QStringLiteral("version")).toInt() != 1 || screens.isEmpty() || screens.size() > 64)
        return false;
    for (int i = 0; i < screens.size(); ++i) {
        const auto file = screens[i].toObject().value(QStringLiteral("file")).toString();
        const QFileInfo png(frame.filePath(file));
        if (file != QString::number(i) + QStringLiteral(".png") || !png.isFile() || png.isSymLink())
            return false;
    }
    return !QFileInfo(frame.filePath(QStringLiteral("doc.json"))).isSymLink();
}

inline void discardFrame(const QDir& folder, const QString& id, bool justCreated = false)
{
    const bool partial = id.endsWith(QStringLiteral(".part"));
    const QFileInfo directory(folder.filePath(id));
    if (!historyName(partial ? id.chopped(5) : id) || directory.isSymLink() || directory.ownerId() != geteuid())
        return;
    const QDir frame(folder.filePath(id));
    static const QRegularExpression owned(QStringLiteral("^([0-9]+\\.png|doc\\.json|meta\\.json)\\z"));
    const auto entries = frame.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    if (!justCreated && (!partial || !entries.empty()) && !validFrame(folder, id))
        return;
    for (const auto& info : entries)
        if (!info.isFile() || info.isSymLink() || !owned.match(info.fileName()).hasMatch())
            return;
    for (const auto& info : entries)
        QFile::remove(info.absoluteFilePath());
    folder.rmdir(id);
}
}
