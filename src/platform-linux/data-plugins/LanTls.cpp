#include "Tls.h"
#include "Util.h"
#include "Identity.h"
#include "Firewall.h"
#include <openssl/pem.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <QLockFile>

namespace localsend {
namespace {
std::string fingerprintFor(X509* cert)
{
    unsigned char bytes[EVP_MAX_MD_SIZE];
    unsigned n=0;
    return cert && X509_digest(cert,EVP_sha256(),bytes,&n) ? hex(bytes,n):std::string{};
}
QString pemFile(const std::wstring& folder) { return QDir(pathOf(folder)).filePath(QStringLiteral("localsend.pem")); }
}
std::unique_ptr<Identity> Identity::loadOrCreate(const std::wstring& folder,std::string* error)
{
    const auto path=pemFile(folder);
    QLockFile lock(path+QStringLiteral(".lock"));
    auto fail=[&]() -> std::unique_ptr<Identity> { *error="Check access to the private LocalSend certificate: "+std::to_string(ERR_peek_last_error());return {}; };
    if (!createPath(folder,true) || !lock.tryLock(3000)) return fail();
    auto id=std::unique_ptr<Identity>(new Identity);
    QFileInfo info(path);
    if (info.isSymLink()) return fail();
    if (info.exists()) {
        if (!info.isFile() || info.ownerId()!=geteuid() || (info.permissions()&QFile::Permissions(0077))) return fail();
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) return fail();
        auto encoded=input.read(65536);
        auto mem=BIO_new_mem_buf(encoded.data(),encoded.size());
        if (!mem) return fail();
        id->m_key=PEM_read_bio_PrivateKey(mem,nullptr,nullptr,const_cast<char*>(""));
        id->m_cert=PEM_read_bio_X509(mem,nullptr,nullptr,nullptr);
        BIO_free(mem);
        if (!id->m_key || !id->m_cert || !X509_check_private_key(id->m_cert,id->m_key)) return fail();
    } else {
        id->m_key=EVP_EC_gen("prime256v1");
        X509* cert=id->m_cert=X509_new();
        if (!cert || !id->m_key || !X509_set_version(cert,2) || !X509_set_pubkey(cert,id->m_key)) return fail();
        auto name=X509_get_subject_name(cert);
        X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,reinterpret_cast<const unsigned char*>("LocalSend"),-1,-1,0);
        X509_set_issuer_name(cert,name);
        ASN1_INTEGER_set(X509_get_serialNumber(cert),1);
        X509_gmtime_adj(X509_getm_notBefore(cert),-3600);
        X509_gmtime_adj(X509_getm_notAfter(cert),315360000L);
        if (!X509_sign(cert,id->m_key,EVP_sha256())) return fail();
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner|QFile::WriteOwner)) return fail();
        auto bio=BIO_new_fd(file.handle(),BIO_NOCLOSE);
        if (!bio) return fail();
        bool ok=PEM_write_bio_PrivateKey(bio,id->m_key,nullptr,nullptr,0,nullptr,nullptr) && PEM_write_bio_X509(bio,cert);
        BIO_free(bio);
        if (!ok || !file.commit()) return fail();
        id->m_created=true;
    }
    id->m_fingerprint=fingerprintFor(id->m_cert);
    return id;
}
bool Identity::forget(const std::wstring& folder) { return QFile::remove(pemFile(folder)) || !QFileInfo::exists(pemFile(folder)); }
Identity::~Identity(){ X509_free(m_cert);EVP_PKEY_free(m_key); }
std::unique_ptr<Credentials> Credentials::acquire(const Identity& identity,Role role,std::string* error)
{
    auto c=std::unique_ptr<Credentials>(new Credentials);
    c->m_role=role;
    auto ctx=c->m_handle=SSL_CTX_new(TLS_method());
    if (!ctx || !SSL_CTX_set_min_proto_version(ctx,TLS1_2_VERSION) || !SSL_CTX_use_certificate(ctx,identity.certificate())
        || !SSL_CTX_use_PrivateKey(ctx,identity.key())) {
        *error="Failed to load LocalSend TLS credentials";return {};
    }
    // LocalSend 使用上层协议传来的证书指纹确认对端。
    SSL_CTX_set_verify(ctx,SSL_VERIFY_PEER,[](int,X509_STORE_CTX*){return 1;});
    return c;
}
Credentials::~Credentials(){ SSL_CTX_free(m_handle); }
TlsChannel::TlsChannel(SOCKET socket,Credentials& cred):m_socket(socket),m_credentials(cred),m_context(SSL_new(cred.handle())) {}
TlsChannel::~TlsChannel(){ SSL_free(m_context); }
bool TlsChannel::handshake(std::string* error)
{
    if (!m_context || !SSL_set_fd(m_context,m_socket)
        || (m_credentials.role()==Credentials::Role::Server ? SSL_accept(m_context):SSL_connect(m_context))!=1) {
        if (error) *error="TLS handshake failed: "+std::to_string(ERR_peek_last_error());
        return false;
    }
    m_peerFingerprint=fingerprintFor(SSL_get0_peer_certificate(m_context));
    m_ready=true;
    return true;
}
int TlsChannel::receive(char* data,int length){return SSL_read(m_context,data,length);}
bool TlsChannel::sendAll(const char* data,std::size_t size)
{
    while (size) {
        size_t wrote=0;
        if (!SSL_write_ex(m_context,data,size,&wrote) || !wrote) return false;
        data+=wrote;size-=wrote;
    }
    return true;
}
void TlsChannel::shutdown(){ if(m_ready && !std::exchange(m_closed,true)) SSL_shutdown(m_context); }
FirewallFacts firewallFacts(const std::wstring&) { return {}; }
}
