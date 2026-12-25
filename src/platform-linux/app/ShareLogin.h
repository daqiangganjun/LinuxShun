#pragma once
#include <QString>

#include <string_view>

namespace ws::credentials {
void askFor(std::wstring_view host); // 上游的 prompt() 不带服务器，先在这里说明
// 上次登录成功但没有保存的原因，取一次即清空。
QString saveProblem();
// 注册网络访问、密钥服务和登录信息的存取。启动时在界面线程调用一次。
void installNetwork();
}
