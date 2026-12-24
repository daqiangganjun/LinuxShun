#pragma once
#include "Desktop.h"
#include <windows.h>
using ULONGLONG = unsigned long long;
using UINT_PTR = uintptr_t;
struct SIZE { long cx, cy; };
inline bool EqualRect(const RECT* a, const RECT* b)
{
    return a->left == b->left && a->right == b->right && a->top == b->top && a->bottom == b->bottom;
}
inline bool IsRectEmpty(const RECT* r) { return r->left >= r->right || r->top >= r->bottom; }
inline bool IntersectRect(RECT* out, const RECT* a, const RECT* b)
{
    *out = {std::max(a->left,b->left), std::max(a->top,b->top), std::min(a->right,b->right), std::min(a->bottom,b->bottom)};
    return !IsRectEmpty(out);
}
bool IsWindow(HWND);
HWND GetForegroundWindow();
void GetWindowThreadProcessId(HWND, DWORD*);
namespace topmost { void activate(HWND); }
