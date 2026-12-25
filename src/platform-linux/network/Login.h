#pragma once
// 共享的登录信息。会话内放在内存，保存交给可替换的密钥服务。
#include <QString>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ws::net {

struct Login {
    QString user; // 可以写成 "域\用户"
    QString password;
    bool operator==(const Login&) const = default;
};

// 保存登录信息的服务。方法会阻塞，不在界面线程调用。除 unlock 外都不弹窗。
class LoginStore {
public:
    enum class Status { Done, Missing, Locked, Unavailable, Failed };
    struct Result {
        Status status = Status::Failed;
        QString reason; // 给用户看的一句话
        explicit operator bool() const { return status == Status::Done; }
    };
    virtual ~LoginStore() = default;
    virtual Result load(const QString& server, Login& login) = 0;
    virtual Result save(const QString& server, const Login& login) = 0;
    virtual Result remove(const QString& server) = 0;
    virtual Result unlock() = 0; // 只由用户操作触发
};
void setLoginStore(std::shared_ptr<LoginStore> store);
std::shared_ptr<LoginStore> loginStore();

// 主机名不分大小写。先看本次会话的，再查一次密钥服务（不弹窗）。
std::optional<Login> login(std::wstring_view server);
void useLogin(std::wstring_view server, const Login& login); // 只在本次会话
void forgetLogin(std::wstring_view server);
bool loginLocked(std::wstring_view server); // 上次查时密钥环锁着
void retryLogins(); // 密钥服务可能已经解锁，下次重新查

}
