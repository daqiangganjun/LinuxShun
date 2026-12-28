#pragma once
#include "Selection.h"
#include <functional>
#include <string>
#include <atomic>
namespace desktop {
// 主程序代发键鼠：参数和应答都是 input 工具的 JSON。须在引擎启动前给出；不给时插件自行向系统申请授权。
using HostInput=std::function<std::string(const std::string& arguments,const std::atomic_bool* canceled)>;
void hostInput(HostInput call);
void watchHostInput(std::function<void(const std::string&)> reason); // 授权状态的一句话
void haltInput(bool on); // 紧急停用时主程序也一并拒绝
void openInputSettings();
int run(int argc,char** argv,std::function<int()> task);
void pauseFile(const std::wstring& path,bool enabled);
bool paused(const std::wstring& path);
gestures::Selected selection(HWND window,bool copy);
void open(const std::wstring& target);
std::wstring expand(const std::wstring& path);
void command(const std::wstring&,const std::wstring&,bool,bool);
bool publishText(const std::wstring& text);
void retryMouse();
// 鼠标接管状态的短码，在输入线程回调。
void watchMouse(std::function<void(const std::string&)> changed);
}
