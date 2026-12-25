#pragma once
// 上游的更新测试用 CNG 现做一把钥匙来签名。这里用 OpenSSL 提供它用到的几个调用。
#include <QByteArray>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>

using ULONG = unsigned long;
using PUCHAR = unsigned char*;
using BCRYPT_ALG_HANDLE = int*;
using BCRYPT_KEY_HANDLE = EVP_PKEY*;
struct BCRYPT_ECCKEY_BLOB { unsigned magic, size; };
constexpr auto BCRYPT_ECDSA_P256_ALGORITHM = "P-256";
constexpr auto BCRYPT_ECCPUBLIC_BLOB = "public";
inline int BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE*, const char*, void*, int) { return 0; }
inline int BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE, int) { return 0; }
inline int BCryptGenerateKeyPair(BCRYPT_ALG_HANDLE, BCRYPT_KEY_HANDLE* key, int, int)
{
    *key = EVP_EC_gen("P-256");
    return *key ? 0 : 1;
}
inline int BCryptFinalizeKeyPair(BCRYPT_KEY_HANDLE, int) { return 0; }
inline int BCryptDestroyKey(BCRYPT_KEY_HANDLE key)
{
    EVP_PKEY_free(key);
    return 0;
}
inline int BCryptExportKey(BCRYPT_KEY_HANDLE key, void*, const char*, PUCHAR out, ULONG, ULONG* size, int)
{
    unsigned char point[65];
    std::size_t length = 0;
    if (EVP_PKEY_get_octet_string_param(key, OSSL_PKEY_PARAM_PUB_KEY, point, sizeof point, &length) != 1 || length != sizeof point) return 1;
    *size = sizeof(BCRYPT_ECCKEY_BLOB) + 64;
    if (out) std::copy(point + 1, point + 65, out + sizeof(BCRYPT_ECCKEY_BLOB));
    return 0;
}
inline int BCryptSignHash(BCRYPT_KEY_HANDLE key, void*, PUCHAR hash, ULONG hashSize, PUCHAR out, ULONG, ULONG* written, int)
{
    auto* context = EVP_PKEY_CTX_new_from_pkey(nullptr, key, nullptr);
    unsigned char der[80];
    std::size_t length = sizeof der;
    const bool ok = EVP_PKEY_sign_init(context) == 1 && EVP_PKEY_sign(context, der, &length, hash, hashSize) == 1;
    EVP_PKEY_CTX_free(context);
    const unsigned char* at = der;
    auto* pair = ok ? d2i_ECDSA_SIG(nullptr, &at, long(length)) : nullptr;
    if (!pair) return 1;
    BN_bn2binpad(ECDSA_SIG_get0_r(pair), out, 32);
    BN_bn2binpad(ECDSA_SIG_get0_s(pair), out + 32, 32);
    ECDSA_SIG_free(pair);
    *written = 64;
    return 0;
}
