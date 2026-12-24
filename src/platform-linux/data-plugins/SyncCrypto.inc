Sha256Stream::Sha256Stream():m_hash(new QCryptographicHash(QCryptographicHash::Sha256)) {}
Sha256Stream::~Sha256Stream(){delete static_cast<QCryptographicHash*>(m_hash);}
void Sha256Stream::add(std::string_view data)
{
    static_cast<QCryptographicHash*>(m_hash)->addData(QByteArrayView(data.data(),data.size()));
}
Bytes Sha256Stream::finish(){return static_cast<QCryptographicHash*>(m_hash)->result().toStdString();}
AesGcm::AesGcm(std::string_view key)
{
    if (key.size()==32) m_key=OPENSSL_memdup(key.data(),32);
}
AesGcm::~AesGcm(){OPENSSL_clear_free(m_key,32);}

static std::optional<Bytes> cryptGcm(const void* key,bool encrypt,std::string_view nonce,std::string_view aad,std::string_view input)
{
    if (!key || nonce.size()!=12 || (!encrypt && input.size()<16) || input.size()>INT_MAX-16 || aad.size()>INT_MAX) return {};
    using Ctx=std::unique_ptr<EVP_CIPHER_CTX,decltype(&EVP_CIPHER_CTX_free)>;
    Ctx ctx(EVP_CIPHER_CTX_new(),EVP_CIPHER_CTX_free);
    const auto* data=reinterpret_cast<const unsigned char*>(input.data());
    const auto size=input.size()-(encrypt?0:16);
    Bytes result(size+16,0);
    auto* out=reinterpret_cast<unsigned char*>(result.data());
    int n=0,last=0;
    if (!ctx || EVP_CipherInit_ex(ctx.get(),EVP_aes_256_gcm(),nullptr,static_cast<const unsigned char*>(key),
            reinterpret_cast<const unsigned char*>(nonce.data()),encrypt)!=1 ||
        EVP_CipherUpdate(ctx.get(),nullptr,&n,reinterpret_cast<const unsigned char*>(aad.data()),aad.size())!=1 ||
        EVP_CipherUpdate(ctx.get(),out,&n,data,size)!=1 ||
        (!encrypt && EVP_CIPHER_CTX_ctrl(ctx.get(),EVP_CTRL_GCM_SET_TAG,16,const_cast<unsigned char*>(data+size))!=1) ||
        EVP_CipherFinal_ex(ctx.get(),out+n,&last)!=1 || size_t(n+last)!=size ||
        (encrypt && EVP_CIPHER_CTX_ctrl(ctx.get(),EVP_CTRL_GCM_GET_TAG,16,out+size)!=1)) return {};
    result.resize(size+(encrypt?16:0));
    return result;
}
Bytes AesGcm::seal(std::string_view nonce,std::string_view aad,std::string_view text) const
{
    return cryptGcm(m_key,true,nonce,aad,text).value_or(Bytes{});
}
std::optional<Bytes> AesGcm::open(std::string_view nonce,std::string_view aad,std::string_view sealed) const
{
    return cryptGcm(m_key,false,nonce,aad,sealed);
}
