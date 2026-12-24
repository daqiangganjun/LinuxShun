#pragma once
// 让上游的 plugin_fake.cpp 原样编译成 Linux 测试插件所需的最少定义。
#include "../../../src/platform-linux/compat/windows.h"
#include <cstring>
#include <cwchar>
#include <iconv.h>
#include <string>
#include <unistd.h>

using ULONG = unsigned long;
constexpr UINT CP_ACP = 0, CP_OEMCP = 1;
constexpr DWORD STD_INPUT_HANDLE = 0, STD_OUTPUT_HANDLE = 1, STD_ERROR_HANDLE = 2, TOKEN_QUERY = 0;
constexpr DWORD SECURITY_MANDATORY_SYSTEM_RID = 0x4000, SECURITY_MANDATORY_HIGH_RID = 0x3000, SECURITY_MANDATORY_MEDIUM_RID = 0x2000;
inline HANDLE GetStdHandle(DWORD fd) { return reinterpret_cast<HANDLE>(std::uintptr_t(fd) + 1); }
inline HANDLE GetCurrentProcess() { return nullptr; }
inline DWORD GetCurrentProcessId() { return DWORD(::getpid()); }
inline bool OpenProcessToken(HANDLE, DWORD, HANDLE*) { return false; }
inline void Sleep(DWORD ms) { ::usleep(ms * 1000); }
inline int _wtoi(const wchar_t* text) { return int(std::wcstol(text, nullptr, 10)); }
inline int WideCharToMultiByte(UINT, DWORD, const wchar_t* text, int size, char* bytes, int room, const char*, bool*)
{
    char buffer[4096];
    const auto coder = ::iconv_open("GB18030", "WCHAR_T");
    auto* in = const_cast<char*>(reinterpret_cast<const char*>(text));
    char* out = buffer;
    std::size_t left = std::size_t(size) * sizeof(wchar_t), space = sizeof buffer;
    ::iconv(coder, &in, &left, &out, &space);
    ::iconv_close(coder);
    const int made = int(out - buffer);
    if (bytes) std::memcpy(bytes, buffer, std::size_t(made < room ? made : room));
    return made;
}
