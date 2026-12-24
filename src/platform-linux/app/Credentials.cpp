#include "Credentials.h"
#include "BackupSecrets.h"
#include "Secrets.h"
#include "Settings.h"
#include "Unsupported.h"
#include <KWallet>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusConnectionInterface>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QMutex>
#include <QSaveFile>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <memory>
#include <cmath>

using namespace Qt::StringLiterals;
namespace ws::credentials {
namespace {
thread_local Status result = Status::Ready;
QMutex mutex;
QString root;
using Values = backupsecrets::Values;
using Wallet = KWallet::Wallet;

Values access(std::function<void(Values&)> edit = {})
{
    QMutexLocker lock(&mutex);
    result = Status::Unavailable;
    if (!available()) {
        unsupported("KWallet::unlockedWallet");
        return {};
    }
    result = Status::Failed;
    const auto name = Wallet::NetworkWallet();
    std::unique_ptr<Wallet> wallet(Wallet::openWallet(name, 0, Wallet::Synchronous));
    if (!wallet || !wallet->isOpen()) return {};
    const auto folder = u"LinuxShun"_s;
    const auto key = QString::fromLatin1(QCryptographicHash::hash((Settings::filePath() + root).toUtf8(), QCryptographicHash::Sha256).toHex());
    Values values;
    if (wallet->hasFolder(folder)) {
        if (!wallet->setFolder(folder)) return {};
        if (wallet->hasEntry(key) && wallet->readMap(key, values) != 0) return {};
    } else if (edit && (!wallet->createFolder(folder) || !wallet->setFolder(folder))) return {};
    if (edit) {
        edit(values);
        if (wallet->writeMap(key, values) != 0) return {};
    }
    result = values.isEmpty() ? Status::Missing : Status::Ready;
    return values;
}
}
bool available()
{
    if (qEnvironmentVariableIsSet("WINSHUN_PREVIEW") || qEnvironmentVariableIsSet("WINSHUN_NESTED")
        || qEnvironmentVariable("QT_QPA_PLATFORM") == u"offscreen") return false;
    auto* bus = QDBusConnection::sessionBus().interface();
    return bus && bus->isServiceRegistered(u"org.kde.kwalletd6"_s).value()
        && Wallet::isEnabled() && Wallet::isOpen(Wallet::NetworkWallet());
}
Status status() { return result; }
void clear() { result = Status::Ready; }
QString problem()
{
    if (result == Status::Unavailable) return u"KWallet 不可用，请先启用并解锁 KDE 钱包。"_s;
    if (result == Status::Failed) return u"KWallet 读写失败，请检查钱包访问权限。"_s;
    return {};
}
}

namespace ws::plugin::secrets {
QString target(const QString& id, const QString& key) { return id + u'/' + key; }
bool write(const QString& id, const QString& key, const QString& value)
{
    credentials::access([&](auto& map) {
        if (value.isEmpty()) map.remove(target(id, key));
        else map.insert(target(id, key), value);
    });
    return credentials::problem().isEmpty();
}
std::optional<QString> read(const QString& id, const QString& key)
{
    const auto map = credentials::access();
    if (!map.contains(target(id, key))) {
        if (credentials::problem().isEmpty()) credentials::result = credentials::Status::Missing;
        return {};
    }
    return map.value(target(id, key));
}
bool remove(const QString& id, const QString& key) { return write(id, key, {}); }
QStringList keysOf(const QString& id)
{
    QStringList list;
    for (const auto& key : credentials::access().keys())
        if (key.startsWith(id + u'/')) list << key.mid(id.size() + 1);
    return list;
}
int removeAll(const QString& id)
{
    int count = 0;
    credentials::access([&](auto& map) {
        for (const auto& key : map.keys()) if (key.startsWith(id + u'/')) count += map.remove(key);
    });
    return credentials::problem().isEmpty() ? count : -1;
}
namespace {
#include "pluginValues.inc"
}

namespace ws::backupsecrets {
namespace {
constexpr QByteArrayView kMagic = "WSB1";
constexpr qsizetype kSaltBytes = 16, kNonceBytes = 12, kTagBytes = 16, kKeyBytes = 32, kNameMost = 256;
constexpr int CRED_MAX_CREDENTIAL_BLOB_SIZE = 5120;
#include "validCredential.inc"

void wipe(QByteArray& data) { OPENSSL_cleanse(data.data(), data.size()); }
QByteArray keysOf(const QString& password, const QByteArray& salt)
{
    QByteArray bytes(64, Qt::Uninitialized);
    auto pass = password.toUtf8();
    const int ok = PKCS5_PBKDF2_HMAC(pass.data(), pass.size(), reinterpret_cast<const unsigned char*>(salt.data()),
        salt.size(), 600000, EVP_sha256(), bytes.size(), reinterpret_cast<unsigned char*>(bytes.data()));
    wipe(pass);
    return ok == 1 ? bytes : QByteArray();
}
bool gcm(bool encrypt, QByteArray key, const QByteArray& nonce, const QByteArray& header, QByteArray& data, QByteArray& tag)
{
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int length = 0, last = 0;
    auto* buffer = reinterpret_cast<unsigned char*>(data.data());
    if (!ctx || EVP_CipherInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr,
            reinterpret_cast<const unsigned char*>(key.data()), reinterpret_cast<const unsigned char*>(nonce.data()), encrypt) != 1)
        return false;
    wipe(key);
    if (EVP_CipherUpdate(ctx.get(), nullptr, &length, reinterpret_cast<const unsigned char*>(header.data()), header.size()) != 1
        || EVP_CipherUpdate(ctx.get(), buffer, &length, buffer, data.size()) != 1) return false;
    if (!encrypt && EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, tag.size(), tag.data()) != 1) return false;
    if (EVP_CipherFinal_ex(ctx.get(), buffer + length, &last) != 1) { wipe(data); return false; }
    return !encrypt || EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, tag.size(), tag.data()) == 1;
}
const auto backupKey = u":backup"_s;
const auto saltKey = u":salt"_s;
}
Values read()
{
    auto map = credentials::access();
    map.remove(backupKey);
    map.remove(saltKey);
    return map;
}
QString write(const Values& values)
{
    for (auto it = values.begin(); it != values.end(); ++it)
        if (!validName(it.key()) || !validValue(it.value())) return u"凭据格式无效"_s;
    credentials::access([&](auto& map) { map.insert(values); });
    return credentials::problem();
}
std::optional<QString> password()
{
    const auto map = credentials::access();
    if (!map.contains(backupKey)) {
        if (credentials::problem().isEmpty()) credentials::result = credentials::Status::Missing;
        return {};
    }
    return map.value(backupKey);
}
bool hasPassword() { return password().has_value(); }
QString setPassword(const QString& password)
{
    if (!password.isEmpty() && password.size() < kShortest) return u"备份密码至少需要 8 个字符"_s;
    QByteArray salt(kSaltBytes, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(salt.data()), salt.size()) != 1) return u"无法生成随机盐"_s;
    credentials::access([&](auto& map) {
        if (password.isEmpty()) { map.remove(backupKey); map.remove(saltKey); }
        else { map.insert(backupKey, password); map.insert(saltKey, QString::fromLatin1(salt.toBase64())); }
    });
    return credentials::problem();
}
QByteArray sealedNow()
{
    auto map = credentials::access();
    const auto pass = map.take(backupKey);
    const auto salt = QByteArray::fromBase64(map.take(saltKey).toLatin1());
    if (pass.isEmpty() || map.isEmpty()) return {};
    auto bytes = seal(map, pass, salt);
    if (bytes.isEmpty()) credentials::result = credentials::Status::Failed;
    return bytes;
}
void useRoot(const QString& name)
{
    QMutexLocker lock(&credentials::mutex);
    credentials::root = name;
}
#include "backupSeal.inc"
}
