#pragma once
#include "Selection.h"
#include <functional>
#include <string>
namespace desktop {
int run(int argc,char** argv,std::function<int()> task);
void pauseFile(const std::wstring& path,bool enabled);
bool paused(const std::wstring& path);
gestures::Selected selection(HWND window,bool copy);
void open(const std::wstring& target);
std::wstring expand(const std::wstring& path);
void command(const std::wstring&,const std::wstring&,bool,bool);
bool publishText(const std::wstring& text);
void retryMouse();
}
