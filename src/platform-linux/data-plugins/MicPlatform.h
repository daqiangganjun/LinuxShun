#pragma once
#include <windows.h>
#include <chrono>
using HRESULT=int;
constexpr int S_OK=0,E_ACCESSDENIED=-13;
struct SIZE { int cx,cy; };
inline std::uint64_t GetTickCount64()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
