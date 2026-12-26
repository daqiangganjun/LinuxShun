#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include <sys/types.h>

// “记住授权”：root 助手写的一条 polkit 规则，外加界面能读到的状态文件。
// 规则目录普通用户读不了，状态文件只用于界面显示和选择启动参数，放行只看规则。
namespace mouse::grant {
inline constexpr auto helperPath="/usr/lib/linuxshun/LinuxShunMouse";
struct Store {
    std::string rules="/etc/polkit-1/rules.d";
    std::string state="/var/lib/linuxshun/mouse-grant";
    uid_t owner=0;
};
// 助手退出码。
enum Exit { Invalid=50, Changed=51, Revoked=52, WriteFailed=53 };

// 状态文件记下生成授权时的助手摘要和设备标识，升级时据此核对并换新摘要。
struct Record {
    std::string helper,device;
    bool operator==(const Record&) const=default;
};
inline constexpr size_t deviceLimit=1500;

std::string fileDigest(const char* path);
std::string token(uid_t uid,const std::string& helperDigest,const std::string& device);
bool validToken(const std::string& value);
bool validUser(const std::string& name);
std::string userName(uid_t uid);
std::string rulePath(const Store& store,uid_t uid);
std::string ruleText(const std::string& user,const std::string& token);
bool write(const Store& store,uid_t uid,const std::string& user,const Record& record);
bool forget(const Store& store,uid_t uid);
bool granted(const Store& store,uid_t uid,const std::string& user,const std::string& token);
std::optional<Record> recorded(const Store& store,uid_t uid);
// 装了新版助手之后：规则与状态原样吻合的换成新摘要，否则撤销。返回被撤销的用户。
std::vector<uid_t> refresh(const Store& store,const std::string& helperDigest,const std::function<std::string(uid_t)>& user=userName);
bool refreshAllowed(uid_t effective,bool viaPkexec,uid_t parentOwner);

// 免密启动的助手意外退出后的自动重连。拔出（9）、撤销（52）和启动、授权类错误不在内。
bool transient(int status,bool crashed);
// 返回下一次重连前要等的毫秒数并记下这一次；10 分钟内满 3 次返回 -1。
int reconnectDelay(std::deque<int64_t>& attempts,int64_t now);
}
