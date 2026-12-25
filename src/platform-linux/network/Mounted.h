#pragma once
// 系统里已挂载的网络目录。只读内核的挂载表，不访问挂载点，因此不会被失联的服务器卡住。
#include <QByteArray>
#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ws::mounted {

struct Mount {
    std::wstring point;
    std::string type;
    std::wstring share; // cifs、davfs 对应的 "\\主机\共享"，其余为空
    bool network = false;
    bool operator==(const Mount&) const = default;
};
std::vector<Mount> table();
void setTable(std::function<QByteArray()> source); // 测试用的挂载表，空则恢复 /proc/self/mountinfo

bool networkType(const QByteArray& type);
std::optional<Mount> of(std::wstring_view path); // path 所在的挂载

// 用户选进索引的网络目录。断开期间挂载表里没有它，仍按网络目录对待。
void setRoots(std::vector<std::wstring> roots);
bool network(std::wstring_view path); // 在网络挂载上，或在断开的网络目录里
// 断开的网络目录：曾经挂载，现在不在挂载表里。
bool detached(std::wstring_view path);
std::wstring lane(std::wstring_view path); // 所在的网络挂载点，本机路径为空

// 索引判断为离线的网络目录，搜索结果据此标注。
void setAway(std::vector<std::wstring> roots);
bool away(std::wstring_view path);
std::vector<std::wstring> awayRoots();
QString server(std::wstring_view path); // 给用户看的服务器名，不知道时为挂载点

}
