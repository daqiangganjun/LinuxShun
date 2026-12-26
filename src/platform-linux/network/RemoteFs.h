#pragma once
// 网络共享的平台边界。上游的索引、重试和判断逻辑只经过这里访问服务器。
// 路径一律是上游的写法："\\主机[:端口]\共享\目录"，WebDAV 为 "\\主机@SSL@端口\目录"。
// 错误一律用上游分类所用的 Win32 错误码，0 为成功。
#include "ChangeWatcher.h"
#include "../core/FileAttributes.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class QString;
class QUrl;

namespace ws::net {

inline constexpr unsigned long kFileTooLarge = 223; // ERROR_FILE_TOO_LARGE
inline constexpr unsigned long kUntrusted = 0x8009'0006; // 上游归为 Problem::Signing 的错误码，这里表示证书不受信任

struct Item {
    std::wstring name;
    unsigned long attributes = 0; // FILE_ATTRIBUTE_*
    std::uint64_t size = 0;
    std::int64_t written = 0; // FILETIME，0 为未知
    std::int64_t created = 0;
};
using Cancelled = std::function<bool()>;

// 一种协议。各方法会阻塞，可从任意线程同时调用。cancelled 为真时尽快返回 ERROR_CANCELLED，不等服务器。
class Transport {
public:
    virtual ~Transport() = default;
    virtual unsigned long list(const std::wstring& path, std::vector<Item>& items, const Cancelled& cancelled) = 0;
    virtual unsigned long stat(const std::wstring& path, Item& item, const Cancelled& cancelled) = 0;
    // 从头读完一个文件。opened 收到大小和时间，data 依次收到内容，任一返回 false 即停止。
    virtual unsigned long read(const std::wstring& path, const std::function<bool(const Item&)>& opened,
        const std::function<bool(std::string_view)>& data) = 0;
    virtual unsigned long shares(const std::wstring&, std::vector<std::wstring>&) { return ERROR_NOT_SUPPORTED; }
    // 等待服务器通知变化，直到 stop 或出错。started 在服务器接受后调用一次。
    virtual unsigned long follow(const std::wstring&, ChangeWatcher::Tell, std::stop_token, const std::function<void()>&,
        const std::function<void(std::vector<FsChange>&&)>&)
    {
        return ERROR_NOT_SUPPORTED;
    }
    virtual void loginChanged(const std::wstring&) {} // 主机的登录信息变了，不再沿用旧连接
    virtual bool available() const { return true; } // 需要的系统库是否齐全
};

enum class Kind { Smb, Dav };
void setTransport(Kind kind, std::shared_ptr<Transport> transport);
std::shared_ptr<Transport> transport(Kind kind);
bool available(Kind kind);

// 按路径选择协议。没有对应实现时返回 ERROR_DEV_NOT_EXIST，共享显示为连不上，不会当成空目录。
unsigned long list(std::wstring_view path, std::vector<Item>& items, const Cancelled& cancelled = {});
unsigned long stat(std::wstring_view path, Item& item, const Cancelled& cancelled = {});
unsigned long read(std::wstring_view path, const std::function<bool(const Item&)>& opened,
    const std::function<bool(std::string_view)>& data);
unsigned long shares(std::wstring_view host, std::vector<std::wstring>& names);

bool isRemote(const QString& path); // "\\\\" 开头的服务器路径
// 用当前的登录信息打开一个共享。密码不对为 ERROR_LOGON_FAILURE，没有权限为 ERROR_ACCESS_DENIED。
unsigned long checkLogin(std::wstring_view path);
bool signInRefused(std::wstring_view host); // SMB 服务器不接受当前的账号
std::pair<std::wstring, std::uint16_t> smbAddress(std::wstring_view host); // "nas:1445"，默认端口 445
// "smb://主机[:端口][/共享/目录]" 转为上游写法。不是 smb 地址时为空。
std::wstring fromSmbUrl(std::wstring_view text);
bool hasPassword(std::wstring_view url); // 地址里写了密码
QUrl urlOf(std::wstring_view path); // 交给系统打开的 smb:// 或 http(s):// 地址
// “复制路径”给用户的文字：服务器路径换成 urlOf 的地址，其余原样。
QString addressOf(const QString& path);

// 当前连接是否按流量计费。由网络状态的实现提供，没有时为否。
void setMeteredProbe(std::function<bool()> probe);
bool metered();

// 注册 Qt 网络的 WebDAV 和 libsmbclient。由需要访问网络的程序在启动时调用。
void install();

}
