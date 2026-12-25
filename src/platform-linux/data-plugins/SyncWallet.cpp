#include "Crypto.h"
#include "Vault.h"
#include <mutex>
namespace shunsync {
using namespace Qt::StringLiterals;
static std::optional<Bytes> wrappingKey()
{
#ifdef SYNC_TEST
    static const auto testKey=randomBytes(32);
    return testKey;
#else
    static std::mutex mutex;
    static Bytes key;
    const std::lock_guard lock(mutex);
    if (!key.empty()) return key;
    // 锁着、没有服务或读写失败都不能当成还没有密钥，否则会换掉已有的身份。
    ws::vault::Vault vault;
    ws::desktop::Support state;
    const auto id=u"sync/key"_s;
    auto data=vault.read(id,state);
    if (state.state!=ws::desktop::State::Ready || (data && data->size()!=32)) {
        qWarning("Cannot read the sync key (%s)",state.code);
        return {};
    }
    if (!data) {
        data=QByteArray::fromStdString(randomBytes(32));
        if (!vault.write(id,*data,state)) {
            qWarning("Cannot save the sync key (%s)",state.code);
            return {};
        }
    }
    key=data->toStdString();
    return key;
#endif
}
std::optional<Bytes> protectForUser(std::string_view secret)
{
    const auto key=wrappingKey();
    if (!key) return {};
    const auto nonce=randomBytes(12);
    auto body=AesGcm(*key).seal(nonce,"linuxshun.sync",secret);
    if (body.empty()) return {};
    return nonce+body;
}
std::optional<Bytes> unprotectForUser(std::string_view blob)
{
    const auto key=wrappingKey();
    if (!key || blob.size()<28) return {};
    return AesGcm(*key).open(blob.substr(0,12),"linuxshun.sync",blob.substr(12));
}
}
