#pragma once
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStorageInfo>
#include <QStandardPaths>
#include <QHostInfo>
#include <QCoreApplication>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <utility>
#include <fcntl.h>
namespace localsend {
inline bool IS_HIGH_SURROGATE(wchar_t c){return c>=0xd800 && c<=0xdbff;}
inline QString pathOf(const std::wstring& path) { return QString::fromStdWString(path); }
inline QByteArray native(const std::wstring& path) { return QFile::encodeName(pathOf(path)); }
class Handle {
    int fd=-1;
public:
    Handle()=default;
    explicit Handle(int h): fd(h) {}
    Handle(const Handle&)=delete;
    Handle& operator=(Handle&& other) noexcept { reset();fd=std::exchange(other.fd,-1);return *this; }
    ~Handle(){reset();}
    bool valid()const{return fd>=0;}
    void reset(){if (valid()) ::close(std::exchange(fd,-1));}
    int get()const{return fd;}
};
inline int beginPart(const std::wstring& path)
{
    int fd=open(native(path),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if (fd>=0) {
        if (flock(fd,LOCK_EX|LOCK_NB)) { close(fd);return -1; }
        fsetxattr(fd,"user.linuxshun.partial","1",1,0);
    }
    return fd;
}
inline bool createPath(const std::wstring& path,bool make)
{
    if (!QDir::isAbsolutePath(pathOf(path))) return false;
    QString current;
    for (auto& part:pathOf(path).split(u'/',Qt::SkipEmptyParts)) {
        if (part==u"..") return false;
        current+=u'/'+part;
        auto file=QFile::encodeName(current);
        struct stat st{};
        if (lstat(file,&st)) {
            if (errno!=ENOENT) return false;
            if (!make) return ::access(QFile::encodeName(QFileInfo(current).absolutePath()),W_OK|X_OK)==0;
            if (mkdir(file,0700) || lstat(file,&st)) return false;
        }
        if (!S_ISDIR(st.st_mode)) return false;
    }
    return ::access(native(path),W_OK|X_OK)==0;
}
}
