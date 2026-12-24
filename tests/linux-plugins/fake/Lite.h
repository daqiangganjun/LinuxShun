#pragma once
#include "windows.h"
#include <codecvt>
#include <cstdlib>
#include <locale>

namespace ws::plugin::lite {
struct Handle {
    explicit Handle(HANDLE handle) : value(handle) {}
    HANDLE get() const { return value; }
    HANDLE value;
};
using Utf8 = std::wstring_convert<std::codecvt_utf8<wchar_t>>;
inline std::string utf8(const std::wstring& text) { return Utf8().to_bytes(text); }
inline std::wstring wide(const std::string& text) { return Utf8().from_bytes(text); }
inline std::wstring environmentVariable(const wchar_t* name)
{
    const char* value = std::getenv(utf8(name).c_str());
    return value ? wide(value) : std::wstring();
}
inline std::wstring ownPath()
{
    char path[4096];
    const auto size = ::readlink("/proc/self/exe", path, sizeof path);
    return size > 0 ? wide(std::string(path, std::size_t(size))) : std::wstring();
}
inline int descriptor(HANDLE handle) { return int(reinterpret_cast<std::uintptr_t>(handle)) - 1; }
inline bool writeAll(HANDLE handle, const std::string& text)
{
    for (std::size_t done = 0; done < text.size();) {
        const auto count = ::write(descriptor(handle), text.data() + done, text.size() - done);
        if (count <= 0) return false;
        done += std::size_t(count);
    }
    return true;
}
class LineReader {
public:
    explicit LineReader(HANDLE handle) : m_fd(descriptor(handle)) {}
    bool next(std::string& line)
    {
        for (;;) {
            if (const auto end = m_buffer.find('\n'); end != std::string::npos) {
                line.assign(m_buffer, 0, end);
                m_buffer.erase(0, end + 1);
                return true;
            }
            char chunk[16384];
            const auto count = ::read(m_fd, chunk, sizeof chunk);
            if (count <= 0) return false;
            m_buffer.append(chunk, std::size_t(count));
        }
    }

private:
    int m_fd;
    std::string m_buffer;
};
}
