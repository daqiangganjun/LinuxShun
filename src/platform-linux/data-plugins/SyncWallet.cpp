#include "Crypto.h"
#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <KWallet>
#include <mutex>
namespace shunsync {
using namespace Qt::StringLiterals;
static std::optional<Bytes> wrappingKey()
{
#ifdef SYNC_TEST
    static const auto testKey=randomBytes(32);
    return testKey;
#else
    using Wallet=KWallet::Wallet;
    static std::mutex mutex;
    static Bytes key;
    const std::lock_guard lock(mutex);
    if (!key.empty()) return key;
    auto* bus=QDBusConnection::sessionBus().interface();
    if (!bus || !bus->isServiceRegistered(u"org.kde.kwalletd6"_s).value() ||
        !Wallet::isEnabled() || !Wallet::isOpen(Wallet::NetworkWallet())) return {};
    std::unique_ptr<Wallet> wallet(Wallet::openWallet(Wallet::NetworkWallet(),0,Wallet::Synchronous));
    const auto folder=u"LinuxShun"_s;
    if (!wallet || (!wallet->hasFolder(folder) && !wallet->createFolder(folder)) || !wallet->setFolder(folder)) return {};
    const auto id=u"shunsync-wrapping-key-v1"_s;
    QByteArray data;
    if (wallet->hasEntry(id)) {
        if (wallet->readEntry(id,data)!=0 || data.size()!=32) return {};
    } else {
        data=QByteArray::fromStdString(randomBytes(32));
        if (wallet->writeEntry(id,data)!=0) return {};
    }
    key=data.toStdString();
    return key;
#endif
}
std::optional<Bytes> protectForUser(std::string_view secret)
{
    const auto key=wrappingKey();
    if (!key) return {};
    const auto nonce=randomBytes(12);
    auto body=AesGcm(*key).seal(nonce,"winshun.sync",secret);
    if (body.empty()) return {};
    return nonce+body;
}
std::optional<Bytes> unprotectForUser(std::string_view blob)
{
    const auto key=wrappingKey();
    if (!key || blob.size()<28) return {};
    return AesGcm(*key).open(blob.substr(0,12),"winshun.sync",blob.substr(12));
}
}
