#pragma once
// 界面里点名 KDE、Dolphin 的句子，在没有它们的桌面上换一种说法。判断依据是服务和程序在不在，不看桌面名称。
namespace ws::linuxtexts {
// capability："windows" 看 KWin 是否在运行，"files" 看有没有 Dolphin。由链接了桌面后端的进程装上（desktop/Select.cpp）。
inline bool (*nativeWords)(const char* capability) = nullptr;
// 没装上时沿用 KDE 的说法。
inline bool native(const char* capability) { return !nativeWords || nativeWords(capability); }
}
