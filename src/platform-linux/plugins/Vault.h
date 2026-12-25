#pragma once
#include "SecretStore.h"
#include <memory>

// 密钥服务里的条目键。存过之后不能改，否则用户保存的内容就找不到了：
//   plugin/<插件标识>/<设置项>   插件里填的密码，UTF-8
//   backup/password              备份密码，UTF-8 的“base64(16 字节盐):密码”
//   sync/key                     剪贴板同步的 32 字节包装密钥，所有配置共用
//   share/<服务器>               网络共享的登录信息，格式见 network/Logins.cpp，所有配置共用
// 配置文件不在默认位置时（--profile、便携目录），前两种加前缀 profile/<配置路径 SHA-256 的前 16 位>/。
namespace ws::vault {
using desktop::Support;

QString prefix(const QString& ini);

// 会阻塞，只在工作线程用。read、write、keys 不弹窗，也不启动服务。
// KDE 登录时钱包已经打开，但在这个接口上仍显示为锁定，直到有程序请求解锁。确认不会弹窗时，这里自动接通。
// KDE 的密钥服务没有运行时按锁定处理，由 unlock 启动。
class Vault {
public:
    Vault();
    std::optional<QByteArray> read(const QString& key, Support& result);
    bool write(const QString& key, const QByteArray& value, Support& result); // 空值为删除
    QStringList keys(const QString& prefix, Support& result);
    bool usable(Support& result); // 能不能读写，不管有没有条目
    bool unlock(Support& result); // 会弹出系统的解锁窗口，只由用户操作触发

private:
    template<class F> auto attempt(F operation, Support& result);
    std::unique_ptr<desktop::SecretStore> m_store; // 预览和离屏测试时为空，不碰用户的密钥服务
};
}
