#pragma once
#include "../compat/windows.h"

// 仅供上游声明用，原生窗口对象由平台层持有。
using HCURSOR = struct HCURSOR__*;
using HBITMAP = struct HBITMAP__*;
using HGDIOBJ = struct HGDIOBJ__*;
using BYTE = unsigned char;
using HWINEVENTHOOK = struct HWINEVENTHOOK__*;
constexpr UINT VK_CONTROL = 17, VK_F12 = 123;
