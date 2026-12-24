#pragma once
#include "../capture/windows.h"
#include "PluginIo.h"
#include <QString>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <utility>
#include <unistd.h>

using ULONGLONG=uint64_t;
constexpr bool FALSE=false;
using ULONG_PTR=uintptr_t;
using UINT_PTR=uintptr_t;
using HBRUSH=void*;
struct SIZE { long cx,cy; };
struct MSLLHOOKSTRUCT { POINT pt; DWORD mouseData=0; uint64_t time=0; };
constexpr UINT VK_F5=116,VK_F8=119;
constexpr UINT VK_APPS=93,VK_BACK=8,VK_BROWSER_BACK=166,VK_BROWSER_FORWARD=167,VK_DELETE=46,
 VK_DOWN=40,VK_ESCAPE=27,VK_INSERT=45,VK_LEFT=37,VK_LWIN=91,VK_MEDIA_NEXT_TRACK=176,
 VK_MEDIA_PLAY_PAUSE=179,VK_MEDIA_PREV_TRACK=177,VK_MENU=18,VK_RIGHT=39,VK_UP=38,
 VK_VOLUME_DOWN=174,VK_VOLUME_MUTE=173,VK_VOLUME_UP=175;
constexpr int WHEEL_DELTA=120;
constexpr bool IS_HIGH_SURROGATE(wchar_t c) { return c>=0xd800 && c<=0xdbff; }
constexpr bool IS_LOW_SURROGATE(wchar_t c) { return c>=0xdc00 && c<=0xdfff; }
inline int WideCharToMultiByte(UINT,UINT,const wchar_t* src,int size,char* dst,int n,void*,void*)
{
    auto s=QString::fromWCharArray(src,size).toUtf8();
    if (dst && n>=s.size()) memcpy(dst,s.data(),s.size());
    return s.size();
}
inline int MultiByteToWideChar(UINT,UINT,const char* src,int size,wchar_t* dst,int n)
{
    auto s=QString::fromUtf8(src,size).toStdWString();
    if (dst && n>=int(s.size())) std::copy(s.begin(),s.end(),dst);
    return s.size();
}
inline DWORD GetEnvironmentVariableW(const wchar_t* name,wchar_t* out,DWORD n)
{
    auto s=QString::fromUtf8(qgetenv(QString::fromWCharArray(name).toUtf8())).toStdWString();
    if (n>s.size()) std::copy(s.begin(),s.end(),out);
    return s.size();
}
inline uint64_t GetTickCount64()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
