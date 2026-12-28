#pragma once
#include "PluginIo.h"
#include "Time.h"
#include "Socket.h"
#include "OpenUri.h"
#include "ProgramFile.h"
#include <QStandardPaths>
#include <QFile>
#include <QSettings>
#include <QLocale>
#include <QString>
#include <csignal>

inline const HANDLE INVALID_HANDLE_VALUE = reinterpret_cast<HANDLE>(intptr_t(-1));
inline constexpr int CSTR_EQUAL=2, TRUE=1, CP_UTF7=65000;
inline constexpr DWORD ERROR_BROKEN_PIPE=EPIPE, ERROR_NO_DATA=ENODATA, ERROR_PIPE_NOT_CONNECTED=ENOTCONN, ERROR_WRITE_FAULT=EIO;
inline bool IS_HIGH_SURROGATE(wchar_t c) { return QChar::isHighSurrogate(c); }
inline bool IS_LOW_SURROGATE(wchar_t c) { return QChar::isLowSurrogate(c); }
inline DWORD GetLastError() { return errno; }
inline void CloseHandle(HANDLE h) { ::close(pluginFd(h)); }
inline int CompareStringOrdinal(const wchar_t* a,int n,const wchar_t* b,int m,int)
{
    return !QString::fromWCharArray(a,n).compare(QString::fromWCharArray(b,m),Qt::CaseInsensitive) ? CSTR_EQUAL : 0;
}
inline bool GetConsoleMode(HANDLE h,DWORD*) { return isatty(pluginFd(h)); }
inline UINT GetConsoleOutputCP() { return CP_UTF8; }
inline bool WriteConsoleW(HANDLE h,const wchar_t* s,DWORD n,DWORD* count,void*)
{
    auto bytes=QString::fromWCharArray(s,n).toUtf8();
    qsizetype offset=0;
    while (offset<bytes.size()) {
        DWORD moved=0;
        if (!WriteFile(h,bytes.data()+offset,bytes.size()-offset,&moved,nullptr) || !moved) return false;
        offset+=moved;
    }
    *count=n;
    return true;
}

namespace ws::cli {
class StartLock {
    int fd=-1;
public:
    bool busy = false;
    explicit StartLock(std::wstring_view name)
    {
        if (name.empty()) return;
        const auto path=pipe::endpoint(name);
        if (path.isEmpty()) return;
        fd=::open((path+".start").constData(),O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
        busy=fd>=0 && ::flock(fd,LOCK_EX|LOCK_NB)<0 && errno==EWOULDBLOCK;
    }
    ~StartLock() { if (fd>=0) ::close(fd); }
};
}
