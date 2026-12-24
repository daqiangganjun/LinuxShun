#pragma once
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ws::clipprivate {
inline bool secure(const QString& path, bool directory, bool create = false)
{
    const int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (directory ? O_DIRECTORY : 0);
    int fd = ::open(QFile::encodeName(path), flags | (create ? O_CREAT : 0), 0600);
    if (fd < 0) return false;
    struct stat st{};
    const bool ok = !::fstat(fd,&st) && st.st_uid == getuid()
        && (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode) && st.st_nlink == 1)
        && !::fchmod(fd,directory ? 0700 : 0600);
    ::close(fd);
    return ok;
}

inline bool directory(const QString& path)
{
    return QDir().mkpath(path,QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)
        && secure(path,true);
}

inline bool open(QFileDevice& file)
{
    return file.open(QIODevice::WriteOnly) && file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
}

inline bool history(const QString& root,bool create)
{
    if (!(create ? directory(root) : secure(root,true))) return false;
    for (auto suffix : {u"",u"-wal",u"-shm",u"-journal"}) {
        auto path=root + QStringLiteral("/clipboard.db") + QString::fromUtf16(suffix);
        if ((create && !*suffix) || QFileInfo::exists(path) || QFileInfo(path).isSymLink())
            if (!secure(path,false,create && !*suffix)) return false;
    }
    for (auto name : {u"/images",u"/projects"}) {
        const auto folder=root+QString::fromUtf16(name);
        if (!create && !QFileInfo::exists(folder) && !QFileInfo(folder).isSymLink()) continue;
        if (!(create ? directory(folder) : secure(folder,true))) return false;
        for (const auto& child : QDir(folder).entryInfoList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::System|QDir::Hidden))
            if (!secure(child.filePath(),false)) return false;
    }
    return true;
}

#ifdef CLIPBOARD_STORAGE_TEST
void checkpoint(const char*);
#else
inline void checkpoint(const char*) {}
#endif
}
