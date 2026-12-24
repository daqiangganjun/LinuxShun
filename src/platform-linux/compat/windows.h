#pragma once
#include <cstdint>

using DWORD = std::uint32_t;
using UINT = unsigned;
using HANDLE = void*;
using HWND = struct HWND__*;
using HMODULE = struct HMODULE__*;
using HICON = struct HICON__*;
using WPARAM = std::uintptr_t;
using LPARAM = std::intptr_t;
using LRESULT = std::intptr_t;
#include "objbase.h"
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct POINT { long x, y; };
struct RECT { long left, top, right, bottom; };
using HKEY = struct HKEY__*;
using HDC = struct HDC__*;
using HRGN = struct HRGN__*;
using HMONITOR = struct HMONITOR__*;
struct INPUT;
#define CALLBACK
constexpr HKEY HKEY_LOCAL_MACHINE = nullptr, HKEY_CURRENT_USER = nullptr;
constexpr DWORD REG_EXPAND_SZ = 2, REG_SZ = 1;
constexpr DWORD ERROR_SUCCESS = 0, ERROR_ACCESS_DENIED = 5, ERROR_FILE_NOT_FOUND = 2,
                ERROR_READ_FAULT = 30, ERROR_CANCELLED = 1223, ERROR_CRC = 23, ERROR_NOT_SUPPORTED = 50;
constexpr UINT MOD_ALT = 1, MOD_CONTROL = 2, MOD_SHIFT = 4, MOD_WIN = 8, MOD_NOREPEAT = 0x4000;
constexpr UINT VK_HOME = 36, VK_END = 35, VK_PRIOR = 33, VK_NEXT = 34, VK_SPACE = 32,
    VK_RETURN = 13, VK_TAB = 9, VK_SNAPSHOT = 44, VK_F1 = 112, VK_SHIFT = 16,
    VK_OEM_1 = 186, VK_OEM_PLUS = 187, VK_OEM_COMMA = 188, VK_OEM_MINUS = 189,
    VK_OEM_PERIOD = 190, VK_OEM_2 = 191, VK_OEM_3 = 192, VK_OEM_4 = 219,
    VK_OEM_5 = 220, VK_OEM_6 = 221, VK_OEM_7 = 222;
constexpr UINT CP_UTF8 = 65001;
using HKL = struct HKL__*;
struct KBDLLHOOKSTRUCT;
constexpr int SW_SHOWNORMAL = 1;
constexpr UINT WM_APP = 0x8000, VK_F24 = 135;
using LONG = long;
using COLORREF = DWORD;
#define RGB(red, green, blue) (COLORREF(red) | (COLORREF(green) << 8) | (COLORREF(blue) << 16))
constexpr DWORD ERROR_NOT_FOUND = 1168, ERROR_UNSUPPORTED_TYPE = 1630, ERROR_BUSY = 170, ERROR_MORE_DATA = 234;
