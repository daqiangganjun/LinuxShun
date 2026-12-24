#pragma once
#include "PrivateFiles.h"
#include <QRegularExpression>
#include <dirent.h>
#include <sys/file.h>

namespace ws::exports {
inline void discard(int root,const QByteArray& name)
{
    const int fd=::openat(root,name.constData(),O_RDONLY|O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC);
    if (fd<0) return;
    struct stat st{};
    if (::fstat(fd,&st) || st.st_uid!=getuid() || ::flock(fd,LOCK_EX|LOCK_NB)) { ::close(fd); return; }
    auto* dir=fdopendir(fd);
    if (!dir) { ::close(fd); return; }
    // 只处理这一层由导出创建的常规文件。拒绝链接和嵌套目录。
    while (auto* entry=readdir(dir)) {
        struct stat file{};
        if (::fstatat(fd,entry->d_name,&file,AT_SYMLINK_NOFOLLOW)==0 && S_ISREG(file.st_mode)
            && file.st_uid==getuid() && file.st_nlink==1) ::unlinkat(fd,entry->d_name,0);
    }
    closedir(dir);
    struct stat after{};
    if (!::fstatat(root,name.constData(),&after,AT_SYMLINK_NOFOLLOW)
        && after.st_ino==st.st_ino && after.st_dev==st.st_dev)
        ::unlinkat(root,name.constData(),AT_REMOVEDIR);
}

inline int openRoot(const QString& root)
{
    if (!root.endsWith(QStringLiteral("/dragged")) || QFileInfo(root).canonicalFilePath()!=root || !clipprivate::secure(root,true)) return -1;
    return ::open(QFile::encodeName(root),O_RDONLY|O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC);
}
// 主程序和退出后的持有进程各持一个共享锁，最后释放者才回收目录。
class Lease {
    int fd=-1;
    QString path;
public:
    Lease() = default;
    Q_DISABLE_COPY(Lease)
    bool acquire(const QString& folder)
    {
        static const QRegularExpression session(QStringLiteral("/dragged/session-[0-9a-f]{32}\\z"));
        if (fd>=0 || !session.match(folder).hasMatch() || QFileInfo(folder).canonicalFilePath()!=folder) return false;
        fd=::open(QFile::encodeName(folder),O_RDONLY|O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC);
        struct stat st{};
        if (fd<0 || ::fstat(fd,&st) || st.st_uid!=getuid() || ::flock(fd,LOCK_SH|LOCK_NB)) return false;
        path=folder;
        return true;
    }
    ~Lease()
    {
        if (fd<0) return;
        struct stat st{};
        const bool valid=!path.isEmpty() && !::fstat(fd,&st);
        ::close(fd);
        if (!valid) return;
        const QFileInfo info(path);
        int root=openRoot(info.absolutePath());
        if (root<0) return;
        const auto name=QFile::encodeName(info.fileName());
        struct stat now{};
        if (!::fstatat(root,name.constData(),&now,AT_SYMLINK_NOFOLLOW) && st.st_dev==now.st_dev && st.st_ino==now.st_ino)
            discard(root,name);
        ::close(root);
    }
};
}
