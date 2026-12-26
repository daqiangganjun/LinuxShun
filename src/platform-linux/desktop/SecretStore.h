#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QStringList>

#include <optional>

namespace ws::desktop {

// 保存密码和密钥。read、write、keys、unlock 会阻塞，只在工作线程调用，任意多个线程都可以。
// 除 unlock 外都不会弹窗。
//
// 条目格式（已固定，改动会让用户保存过的内容找不到）：
//   属性 application=linuxshun，key=<调用方给的键>，没有别的属性。
//   标签只给人看，不参与查找。内容为调用方给的原始字节。
// 键按用途分段，例如 "share/nas"、"plugin/winshun.translate/apiKey"、"backup/password"、"sync/key"。
//
// result.code：
//   ok            成功
//   not-found     没有这个键（state 为 Ready，read 返回空）
//   locked        密钥环锁着（NeedsConsent）。需要时由用户操作触发 unlock
//   no-collection 还没有默认密钥环（NeedsConsent）。unlock 会请用户创建
//   dismissed     用户取消了解锁（NeedsConsent）
//   no-service    没有密钥服务（Unsupported）
//   service-lost  服务中途退出（Failed）
//   timeout       服务没有应答（Failed）
//   rejected      服务拒绝或应答有误（Failed）
struct SecretStore : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "secrets";
    static std::vector<Candidate<SecretStore>> candidates();
    static std::unique_ptr<SecretStore> none(Support why);
    virtual std::optional<QByteArray> read(const QString& key, Support& result) = 0;
    virtual bool write(const QString& key, const QByteArray& value, Support& result) = 0; // 空值为删除
    // 以 prefix 开头的键。有锁着的条目时返回能看到的部分，并把 result 设为 locked。
    virtual QStringList keys(const QString& prefix, Support& result) = 0;
    // 弹出密钥服务自己的窗口，等用户解锁或取消。只能由用户操作触发。
    virtual bool unlock(Support& result) = 0;
};

}
