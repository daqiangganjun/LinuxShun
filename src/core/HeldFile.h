#pragma once
#ifdef __linux__
#include "PosixPath.h"
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <QFile>
#endif

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

// No Qt here: the plugins built without it keep files too.

namespace ws {

// Whether `path` is there but does not open: another program has it for a
// moment and lets nobody read it (antivirus, a backup, a sync drive). Waits
// for it up to `patience`. Such a file is not an empty one: whoever reads a
// file whole and later writes it whole (settings, favorites, the kept pins)
// asks this first, and while it says yes neither takes it for empty nor
// writes over it.
inline bool fileHeld(const std::wstring& path, std::chrono::milliseconds patience)
{
    using namespace std::chrono_literals;
    const auto until = std::chrono::steady_clock::now() + patience;
    for (std::chrono::milliseconds pause = 10ms;; pause = std::min<std::chrono::milliseconds>(pause * 2, 100ms)) {
        // Shared as the C runtime and QFile open it, which are who reads it next.
#ifdef _WIN32
        const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            ::CloseHandle(file);
            return false;
        }
        const DWORD error = ::GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_INVALID_NAME || error == ERROR_BAD_NETPATH)
            return false; // none there
#else
        QFile file(QString::fromStdWString(path));
#ifdef _WIN32
        if (file.open(QIODevice::ReadOnly) || !file.exists())
#else
        if (posix::openForLoad(file) != posix::Read::Unknown)
#endif
            return false;
#endif
        if (std::chrono::steady_clock::now() >= until)
            return true;
        std::this_thread::sleep_for(pause);
    }
}

} // namespace ws
