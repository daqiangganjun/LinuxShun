#pragma once
#include <windows.h>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <poll.h>
#include <unistd.h>
#include <cerrno>

inline constexpr int STD_INPUT_HANDLE = 0, STD_OUTPUT_HANDLE = 1, STD_ERROR_HANDLE = 2;
inline HANDLE GetStdHandle(int fd) { return reinterpret_cast<HANDLE>(intptr_t(fd + 1)); }
inline int pluginFd(HANDLE h) { return int(intptr_t(h) - 1); }
inline bool pluginInputReady(HANDLE h, int timeout = 0)
{
    pollfd descriptor{pluginFd(h), POLLIN, 0};
    int ready;
    do ready = poll(&descriptor, 1, timeout); while (ready < 0 && errno == EINTR);
    return ready != 0;
}
inline bool ReadFile(HANDLE h, char* data, DWORD length, DWORD* count, void*)
{
    ssize_t n;
    do n = ::read(pluginFd(h), data, length); while (n < 0 && errno == EINTR);
    *count = n > 0 ? n : 0;
    return n >= 0;
}
inline bool WriteFile(HANDLE h, const char* data, DWORD length, DWORD* count, void*)
{
    ssize_t n;
    do n = ::write(pluginFd(h), data, length); while (n < 0 && errno == EINTR);
    *count = n > 0 ? n : 0;
    return n >= 0;
}
inline void CharLowerBuffW(wchar_t* data, DWORD size)
{
    for (DWORD i = 0; i < size; ++i) data[i] = QChar::toLower(char32_t(data[i]));
}
