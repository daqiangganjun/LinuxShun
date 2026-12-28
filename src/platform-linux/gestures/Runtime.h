#pragma once
#include "Drawing.h"
#include "Entry.h"
#include "Gesture.h"
#include "QrEncode.h"
#include <functional>

constexpr int VK_LBUTTON=1,VK_RBUTTON=2,VK_MBUTTON=4,VK_XBUTTON1=5,VK_XBUTTON2=6,VK_RWIN=92,
 GA_ROOT=2,XBUTTON1=1,XBUTTON2=2;
inline WORD HIWORD(unsigned number){return number>>16;}
inline DWORD GetCurrentProcessId(){return getpid();}
inline HWND GetAncestor(HWND target,int){return target;}
HWND WindowFromPoint(POINT p);
HWND GetForegroundWindow();
void GetWindowThreadProcessId(HWND w,DWORD* pid);
bool IsWindow(HWND w);
void GetCursorPos(POINT* point);
int GetAsyncKeyState(int key);
namespace desktop {
// 桌面与面板（plasmashell）共用的句柄：和原版一样可以起笔，窗口类动作不作用于它。
inline const HWND shellSurface=reinterpret_cast<HWND>(~uintptr_t(0));
using Notify=std::function<void(const std::wstring&)>;
void sync(std::function<void()> fn);
void afterOverlay(std::function<void()> request);
struct Hooks;
void start(Hooks hooks,std::function<void()> cancel,std::function<void()> closeBar,Notify notify,
           std::function<void()> denied,std::function<void()> pointerDenied);
void stop();
int mask(const gestures::Settings& s,bool left,bool wheel,bool suspended);
void configure(std::string id,bool keyboard,bool pointer);
void pauseMouse(bool on); // 暂停手势时不自动接管
void replay(gestures::MouseButton button,bool click);
bool fullscreen(HWND w);
std::wstring program(HWND w);
bool unchanged(HWND w);
bool hasSelection();
void watchSelection(bool);
bool publishCode(const QImage& image);
void send(HWND w,const std::vector<uint16_t>& keys);
void window(HWND root,gestures::Builtin action);
void brightness(int delta);
void volume(int delta);
void lock();
bool copyCode(const gestures::QrCode& code);
void keyboard(bool on,Notify report,std::function<void()> denied);
bool stroke(const QList<unsigned>& keys);
void closeKeyboard();
}
