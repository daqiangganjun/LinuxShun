#include "IndexSignature.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include "../sandbox/Official.h"
#include <memory>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>
#endif

#include <string_view>

using namespace Qt::StringLiterals;

namespace ws::plugin::signing {

namespace {

// Same as WinShun-plugins/keys/<id>.pub; rotation: WinShun-plugins/keys/README.md
constexpr struct {
    std::u16string_view id;
    std::string_view xy;
} kIndexKeys[] = {
#ifdef __linux__
    // LinuxShun-plugins 的签名公钥；私钥不在仓库里，见 src/platform-linux/packaging/library.py。
    {u"linuxshun-index-2026a", "9f61dfe24242ad20606d6d1963817c3c6e8bc47f6d8b50a1b33b71fcc9757d3c9f33b723493d1c208cd2124b9bfb0d4a1ba86903d6b9b59a60f82811e33d6b7c"},
#else
    {u"ws-index-2026a", "09148082336ebf8e95fdb36a163f0bf8a11b58284e2bd5ff8e93b9905d56ebd04034298bb42868797407dcc5f14368ad304ea82025f04750d81fc5717bf3f857"},
#endif
};

constexpr qsizetype kCoordinateBytes = 32;

#ifdef _WIN32
bool succeeded(NTSTATUS status) { return status == 0; } // STATUS_SUCCESS

// The key as CNG takes it, in `key`; close the algorithm with `alg`.
bool importKey(const QByteArray& xy, BCRYPT_ALG_HANDLE* alg, BCRYPT_KEY_HANDLE* key)
{
    if (xy.size() != 2 * kCoordinateBytes)
        return false;
    if (!succeeded(::BCryptOpenAlgorithmProvider(alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0)))
        return false;
    QByteArray blob(static_cast<qsizetype>(sizeof(BCRYPT_ECCKEY_BLOB)), '\0');
    auto* header = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
    header->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    header->cbKey = kCoordinateBytes;
    blob.append(xy);
    if (succeeded(::BCryptImportKeyPair(*alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, key, reinterpret_cast<PUCHAR>(blob.data()),
            static_cast<ULONG>(blob.size()), 0)))
        return true;
    ::BCryptCloseAlgorithmProvider(*alg, 0);
    return false;
}
#else
template <auto release>
struct Release {
    template <typename T> void operator()(T* value) const { release(value); }
};
using Key = std::unique_ptr<EVP_PKEY, Release<EVP_PKEY_free>>;

Key importKey(const QByteArray& xy)
{
    if (xy.size() != 2 * kCoordinateBytes) return {};
    QByteArray point = '\x04' + xy;
    char group[] = "prime256v1";
    const OSSL_PARAM parts[] {OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, group, 0),
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, point.data(), std::size_t(point.size())), OSSL_PARAM_construct_end()};
    using Context = std::unique_ptr<EVP_PKEY_CTX, Release<EVP_PKEY_CTX_free>>;
    const Context maker(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
    EVP_PKEY* made = nullptr;
    if (!maker || EVP_PKEY_fromdata_init(maker.get()) != 1
        || EVP_PKEY_fromdata(maker.get(), &made, EVP_PKEY_PUBLIC_KEY, const_cast<OSSL_PARAM*>(parts)) != 1)
        return {};
    Key key(made);
    const Context checker(EVP_PKEY_CTX_new_from_pkey(nullptr, key.get(), nullptr));
    return checker && EVP_PKEY_public_check(checker.get()) == 1 ? std::move(key) : Key();
}
#endif

} // namespace

const QList<PublicKey>& indexKeys()
{
    static const QList<PublicKey> keys = [] {
        QList<PublicKey> list;
        for (const auto& k : kIndexKeys)
            list.push_back({QString::fromUtf16(k.id.data(), static_cast<qsizetype>(k.id.size())),
                QByteArray::fromHex(QByteArray(k.xy.data(), static_cast<qsizetype>(k.xy.size())))});
#ifdef __linux__
        // 测试用的临时公钥，"编号:128 位十六进制"。
        if (const auto extra = official::kDevelopment ? qgetenv("WINSHUN_PLUGIN_TEST_KEY").split(':') : QList<QByteArray>(); extra.size() == 2)
            list.push_back({QString::fromLatin1(extra[0]), QByteArray::fromHex(extra[1])});
#endif
        return list;
    }();
    return keys;
}

bool importable(const QByteArray& xy)
{
#ifdef __linux__
    return bool(importKey(xy));
#else
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    if (!importKey(xy, &alg, &key))
        return false;
    ::BCryptDestroyKey(key);
    ::BCryptCloseAlgorithmProvider(alg, 0);
    return true;
#endif
}

std::optional<QList<Signature>> parseFile(const QByteArray& sigFile, QString* error)
{
    const auto fail = [error](const QString& why) {
        if (error)
            *error = why;
        return std::nullopt;
    };
    if (sigFile.size() > kMaxSignatureBytes)
        return fail(u"签名文件太大"_s);
    const QJsonDocument document = QJsonDocument::fromJson(sigFile);
    if (!document.isObject())
        return fail(u"签名文件不是 JSON"_s);
    const QJsonObject root = document.object();
    if (root.value(u"schema"_s).toInt() != 1)
        return fail(u"不认识的签名文件 schema"_s);
    const QJsonArray entries = root.value(u"signatures"_s).toArray();
    if (entries.isEmpty() || entries.size() > 4)
        return fail(u"签名文件里要有 1 到 4 项签名"_s);
    static const QRegularExpression keyId(u"^[a-z0-9-]{1,40}$"_s);
    QList<Signature> list;
    for (const QJsonValue value : entries) {
        const QJsonObject o = value.toObject();
        if (o.value(u"algorithm"_s).toString() != u"ecdsa-p256-sha256"_s)
            continue; // another algorithm: for later
        const QString key = o.value(u"key"_s).toString();
        if (!keyId.match(key).hasMatch())
            continue;
        const auto decoded = QByteArray::fromBase64Encoding(o.value(u"signature"_s).toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() != 2 * kCoordinateBytes)
            continue;
        list.push_back({key, decoded.decoded});
    }
    if (list.isEmpty())
        return fail(u"签名文件里没有能用的签名"_s);
    return list;
}

bool verifyP256(const QByteArray& data, const QByteArray& rs, const QByteArray& xy)
{
    if (rs.size() != 2 * kCoordinateBytes)
        return false;
#ifdef __linux__
    const Key key = importKey(xy);
    const auto* bytes = reinterpret_cast<const unsigned char*>(rs.constData());
    const std::unique_ptr<ECDSA_SIG, Release<ECDSA_SIG_free>> pair(ECDSA_SIG_new());
    BIGNUM* r = BN_bin2bn(bytes, int(kCoordinateBytes), nullptr);
    BIGNUM* s = BN_bin2bn(bytes + kCoordinateBytes, int(kCoordinateBytes), nullptr);
    if (!pair || !r || !s || ECDSA_SIG_set0(pair.get(), r, s) != 1) {
        BN_free(r);
        BN_free(s);
        return false;
    }
    unsigned char* der = nullptr;
    const int length = i2d_ECDSA_SIG(pair.get(), &der);
    const std::unique_ptr<EVP_MD_CTX, Release<EVP_MD_CTX_free>> hash(EVP_MD_CTX_new());
    const bool ok = key && length > 0 && hash && EVP_DigestVerifyInit(hash.get(), nullptr, EVP_sha256(), nullptr, key.get()) == 1
        && EVP_DigestVerify(hash.get(), der, std::size_t(length), reinterpret_cast<const unsigned char*>(data.constData()), std::size_t(data.size())) == 1;
    OPENSSL_free(der);
    return ok;
#else
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    if (!importKey(xy, &alg, &key))
        return false;
    UCHAR hash[32] = {};
    bool ok = succeeded(::BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.constData())),
                    static_cast<ULONG>(data.size()), hash, sizeof(hash)))
        && succeeded(::BCryptVerifySignature(key, nullptr, hash, sizeof(hash), reinterpret_cast<PUCHAR>(const_cast<char*>(rs.constData())),
            static_cast<ULONG>(rs.size()), 0));
    ::BCryptDestroyKey(key);
    ::BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
#endif
}

Verdict verify(const QByteArray& index, const QByteArray& sigFile, const QList<PublicKey>& keys)
{
    Verdict verdict;
    QString error;
    const std::optional<QList<Signature>> signatures = parseFile(sigFile, &error);
    if (!signatures) {
        verdict.why = error;
        return verdict;
    }
    bool known = false;
    for (const Signature& s : *signatures) {
        for (const PublicKey& k : keys) {
            if (k.id != s.key)
                continue;
            known = true;
            if (verifyP256(index, s.rs, k.xy)) {
                verdict.ok = true;
                verdict.key = k.id;
                return verdict;
            }
        }
    }
    verdict.why = known ? u"签名对不上"_s : u"签名用的钥匙这个版本不认识"_s;
    return verdict;
}

} // namespace ws::plugin::signing
