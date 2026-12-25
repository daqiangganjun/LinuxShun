#pragma once
#include "Login.h"
namespace ws::desktop { struct SecretStore; }
namespace ws::net {
// 把共享的登录信息存进桌面的密钥服务，键为 "share/<服务器>"。
std::shared_ptr<LoginStore> makeLoginStore(std::shared_ptr<desktop::SecretStore> secrets);
}
