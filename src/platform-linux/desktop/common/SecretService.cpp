#include "SecretService.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QEventLoop>
#include <QMutex>
#include <QTimer>

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <atomic>

struct WsSecret {
    QDBusObjectPath session;
    QByteArray parameters;
    QByteArray value;
    QString contentType;
};
Q_DECLARE_METATYPE(WsSecret)
static QDBusArgument& operator<<(QDBusArgument& to, const WsSecret& s)
{
    to.beginStructure();
    to << s.session << s.parameters << s.value << s.contentType;
    to.endStructure();
    return to;
}
static const QDBusArgument& operator>>(const QDBusArgument& from, WsSecret& s)
{
    from.beginStructure();
    from >> s.session >> s.parameters >> s.value >> s.contentType;
    from.endStructure();
    return from;
}

namespace ws::desktop {
using namespace Qt::StringLiterals;

namespace {
const auto kService = u"org.freedesktop.secrets"_s;
const auto kRoot = u"/org/freedesktop/secrets"_s;
const auto kPrefix = u"org.freedesktop.Secret."_s;
constexpr int kProbeMs = 100;
using Attributes = QMap<QString, QString>;

Support ok() { return {State::Ready, "ok", {}}; }
Support notFound() { return {State::Ready, "not-found", {}}; }
Support locked() { return {State::NeedsConsent, "locked", u"密钥环已锁定，需要先解锁。"_s}; }
Support noCollection() { return {State::NeedsConsent, "no-collection", u"还没有默认密钥环，需要先创建一个。"_s}; }
Support dismissed() { return {State::NeedsConsent, "dismissed", u"已取消解锁密钥环。"_s}; }
Support noService()
{
    return {State::Unsupported, "no-service", u"没有可用的密钥服务，请安装并启用 GNOME Keyring、KWallet 或 KeePassXC 中的一个。"_s};
}
Support lost() { return {State::Failed, "service-lost", u"密钥服务中途退出，请重试。"_s}; }
Support timeout() { return {State::Failed, "timeout", u"密钥服务没有应答，请稍后重试。"_s}; }
Support rejected() { return {State::Failed, "rejected", u"密钥服务拒绝了请求，请检查它的设置。"_s}; }

// 标签只给人看。
QString labelOf(const QString& key)
{
    const auto rest = key.section(u'/', 1);
    if (key.startsWith(u"share/")) return u"LinuxShun 网络共享 "_s + rest;
    if (key.startsWith(u"plugin/")) return u"LinuxShun 插件 "_s + rest;
    if (key.startsWith(u"backup/")) return u"LinuxShun 备份 "_s + rest;
    if (key.startsWith(u"sync/")) return u"LinuxShun 同步 "_s + rest;
    return u"LinuxShun "_s + key;
}

struct BnFree { void operator()(BIGNUM* n) const { BN_clear_free(n); } };
using Number = std::unique_ptr<BIGNUM, BnFree>;
struct CtxFree { void operator()(BN_CTX* c) const { BN_CTX_free(c); } };
struct CipherFree { void operator()(EVP_CIPHER_CTX* c) const { EVP_CIPHER_CTX_free(c); } };

// dh-ietf1024-sha256-aes128-cbc-pkcs7：RFC 2409 第二组，HKDF-SHA256 取 16 字节，AES-128-CBC。
class Exchange {
public:
    static constexpr int kBytes = 128;
    Exchange()
    {
        BIGNUM* prime = nullptr;
        BN_hex2bn(&prime, "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD"
                          "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
                          "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE65381FFFFFFFFFFFFFFFF");
        m_prime.reset(prime);
        const Number base(BN_new());
        BN_set_word(base.get(), 2);
        // KWallet（ksecretd）会把以 0xff 开头的公钥当成负数，得出的密钥不一致。
        do {
            m_private.reset(BN_new());
            BN_priv_rand(m_private.get(), 1023, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY);
            BN_set_flags(m_private.get(), BN_FLG_CONSTTIME);
            m_public = power(base.get());
        } while (m_public.startsWith('\xff') || m_public.startsWith('\0'));
    }
    const QByteArray& publicKey() const { return m_public; }
    // 对方的公钥不合理时为空，这一对密钥不能用时没有值。
    std::optional<QByteArray> key(const QByteArray& theirs) const
    {
        const Number other(BN_bin2bn(reinterpret_cast<const unsigned char*>(theirs.constData()), int(theirs.size()), nullptr));
        const Number most(BN_dup(m_prime.get()));
        BN_sub_word(most.get(), 1);
        if (!other || BN_cmp(other.get(), BN_value_one()) <= 0 || BN_cmp(other.get(), most.get()) >= 0) return QByteArray();
        QByteArray shared = power(other.get());
        if (shared.startsWith('\0')) return {}; // 开头的零要不要算进去，各实现不一致（ksecretd 不算）
        const QByteArray salt(32, '\0');
        QByteArray pseudo = hmac(salt, shared);
        QByteArray out = hmac(pseudo, QByteArray(1, '\x01')).first(16);
        OPENSSL_cleanse(shared.data(), size_t(shared.size()));
        OPENSSL_cleanse(pseudo.data(), size_t(pseudo.size()));
        return out;
    }

private:
    QByteArray power(const BIGNUM* base) const
    {
        const std::unique_ptr<BN_CTX, CtxFree> context(BN_CTX_new());
        const Number result(BN_new());
        QByteArray bytes(kBytes, '\0');
        if (!BN_mod_exp(result.get(), base, m_private.get(), m_prime.get(), context.get())
            || BN_bn2binpad(result.get(), reinterpret_cast<unsigned char*>(bytes.data()), kBytes) != kBytes)
            return {};
        return bytes;
    }
    static QByteArray hmac(const QByteArray& key, const QByteArray& data)
    {
        QByteArray out(32, '\0');
        unsigned size = 0;
        HMAC(EVP_sha256(), key.constData(), int(key.size()), reinterpret_cast<const unsigned char*>(data.constData()), size_t(data.size()),
            reinterpret_cast<unsigned char*>(out.data()), &size);
        return out;
    }

    Number m_prime, m_private;
    QByteArray m_public;
};

std::optional<QByteArray> aes(bool encrypt, const QByteArray& key, const QByteArray& iv, const QByteArray& data)
{
    if (key.size() != 16 || iv.size() != 16) return {};
    const std::unique_ptr<EVP_CIPHER_CTX, CipherFree> context(EVP_CIPHER_CTX_new());
    const auto bytes = [](const QByteArray& b) { return reinterpret_cast<const unsigned char*>(b.constData()); };
    QByteArray out(data.size() + 16, '\0');
    auto* const to = reinterpret_cast<unsigned char*>(out.data());
    int done = 0, last = 0;
    if (EVP_CipherInit_ex(context.get(), EVP_aes_128_cbc(), nullptr, bytes(key), bytes(iv), encrypt) != 1
        || EVP_CipherUpdate(context.get(), to, &done, bytes(data), int(data.size())) != 1
        || EVP_CipherFinal_ex(context.get(), to + done, &last) != 1)
        return {};
    out.truncate(done + last);
    return out;
}

// 等密钥服务自己的窗口。在工作线程里跑一个局部事件循环。
class PromptWait final : public QObject {
    Q_OBJECT
public:
    enum class End { Timeout, Done, Dismissed, Lost } end = End::Timeout;
    QVariant result;
    QEventLoop loop;
public slots:
    void completed(bool cancelled, const QDBusVariant& value)
    {
        end = cancelled ? End::Dismissed : End::Done;
        result = value.variant();
        loop.quit();
    }
};

class SecretService final : public SecretStore {
    Q_OBJECT
public:
    explicit SecretService(SecretServiceOptions options) : m_options(std::move(options))
    {
        qDBusRegisterMetaType<WsSecret>();
        qDBusRegisterMetaType<Attributes>();
        static std::atomic<int> serial {0};
        m_name = u"linuxshun-secrets-%1"_s.arg(++serial);
        // 自己的连接：主连接关闭或忙碌时互不影响。
        auto bus = m_options.address.isEmpty() ? QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_name)
                                               : QDBusConnection::connectToBus(m_options.address, m_name);
        auto* const watcher = new QDBusServiceWatcher(kService, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] { set(ok()); });
        connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { probe(); });
        probe();
    }
    ~SecretService() override { QDBusConnection::disconnectFromBus(m_name); }

    const char* name() const override { return "secret-service"; }
    Support support() const override
    {
        QMutexLocker lock(&m_mutex);
        return m_support;
    }

    std::optional<QByteArray> read(const QString& key, Support& result) override
    {
        Run run(this, result);
        QStringList open, shut;
        if (!run.search({{u"application"_s, u"linuxshun"_s}, {u"key"_s, key}}, open, shut)) return {};
        if (open.isEmpty()) {
            if (!shut.isEmpty()) result = locked();
            else if (run.defaultCollection()) result = notFound();
            return {};
        }
        if (!run.open()) return {};
        const auto reply = run.call(open.first(), u"Item"_s, u"GetSecret"_s, {QVariant::fromValue(QDBusObjectPath(run.session))});
        if (run.failed(reply, 1)) return {};
        const auto secret = qdbus_cast<WsSecret>(reply.arguments().first());
        auto value = run.key.isEmpty() ? std::optional(secret.value) : aes(false, run.key, secret.parameters, secret.value);
        result = value ? ok() : rejected();
        return value;
    }

    bool write(const QString& key, const QByteArray& value, Support& result) override
    {
        Run run(this, result);
        const Attributes attributes {{u"application"_s, u"linuxshun"_s}, {u"key"_s, key}};
        QStringList open, shut;
        if (!run.search(attributes, open, shut)) return false;
        if (!shut.isEmpty()) { result = locked(); return false; }
        if (value.isEmpty()) {
            for (const auto& item : std::as_const(open)) {
                const auto reply = run.call(item, u"Item"_s, u"Delete"_s, {});
                if (run.failed(reply, 1) || run.wantsPrompt(reply.arguments().first())) return false;
            }
            if (open.isEmpty() && !run.defaultCollection()) return false; // 锁着的集合里可能有
            result = ok();
            return true;
        }
        const auto collection = open.isEmpty() ? run.defaultCollection() : std::optional(QString());
        if (!collection || !run.open()) return false;
        WsSecret secret {QDBusObjectPath(run.session), {}, value, u"application/octet-stream"_s};
        if (!run.key.isEmpty()) {
            secret.parameters.resize(16);
            RAND_bytes(reinterpret_cast<unsigned char*>(secret.parameters.data()), 16);
            const auto sealed = aes(true, run.key, secret.parameters, value);
            if (!sealed) { result = rejected(); return false; }
            secret.value = *sealed;
        }
        for (const auto& item : std::as_const(open))
            if (run.failed(run.call(item, u"Item"_s, u"SetSecret"_s, {QVariant::fromValue(secret)}), 0)) return false;
        if (open.isEmpty()) {
            const QVariantMap properties {{kPrefix + u"Item.Label"_s, labelOf(key)},
                {kPrefix + u"Item.Attributes"_s, QVariant::fromValue(attributes)}};
            const auto reply = run.call(*collection, u"Collection"_s, u"CreateItem"_s, {properties, QVariant::fromValue(secret), true});
            if (run.failed(reply, 2) || run.wantsPrompt(reply.arguments()[1])) return false;
        }
        result = ok();
        return true;
    }

    QStringList keys(const QString& prefix, Support& result) override
    {
        Run run(this, result);
        QStringList open, shut, found;
        if (!run.search({{u"application"_s, u"linuxshun"_s}}, open, shut)) return {};
        for (const auto& item : open + shut) {
            const auto value = run.property(item, u"Item"_s, u"Attributes"_s);
            if (!value.isValid()) return {};
            const auto key = qdbus_cast<Attributes>(value).value(u"key"_s);
            if (!key.isEmpty() && key.startsWith(prefix) && !found.contains(key)) found << key;
        }
        found.sort();
        if (!shut.isEmpty()) result = locked();
        else if (!open.isEmpty() || run.defaultCollection()) result = ok();
        return found;
    }

    bool unlock(Support& result) override
    {
        Run run(this, result);
        QStringList open, shut;
        if (!run.search({{u"application"_s, u"linuxshun"_s}}, open, shut)) return false;
        const auto alias = run.alias();
        if (!alias) return false;
        if (*alias == u"/") {
            const QVariantMap properties {{kPrefix + u"Collection.Label"_s, u"Default"_s}};
            const auto reply = run.call(kRoot, u"Service"_s, u"CreateCollection"_s, {properties, u"default"_s});
            return !run.failed(reply, 2) && run.prompt(reply.arguments()[1].value<QDBusObjectPath>().path());
        }
        QList<QDBusObjectPath> wanted {QDBusObjectPath(*alias)};
        for (const auto& item : std::as_const(shut)) wanted << QDBusObjectPath(item); // 可能在别的集合里
        const auto reply = run.call(kRoot, u"Service"_s, u"Unlock"_s, {QVariant::fromValue(wanted)});
        return !run.failed(reply, 2) && run.prompt(reply.arguments()[1].value<QDBusObjectPath>().path());
    }

private:
    // 一次操作：自己的加密会话，结束时关闭并记下结果。
    struct Run {
        SecretService* const self;
        Support& result;
        QDBusConnection bus;
        QString session;
        QByteArray key;
        mutable QString last; // 最近调用的方法名，用于日志

        Run(SecretService* store, Support& to) : self(store), result(to), bus(store->m_name) { result = rejected(); }
        ~Run()
        {
            if (!session.isEmpty()) call(session, u"Session"_s, u"Close"_s, {});
            if (!key.isEmpty()) OPENSSL_cleanse(key.data(), size_t(key.size()));
            self->set(result);
        }
        QDBusMessage call(const QString& path, const QString& interface, const QString& method, const QVariantList& arguments) const
        {
            return send(path, kPrefix + interface, method, arguments);
        }
        QDBusMessage send(const QString& path, const QString& interface, const QString& method, const QVariantList& arguments) const
        {
            auto message = QDBusMessage::createMethodCall(kService, path, interface, method);
            message.setArguments(arguments);
            last = method;
            return bus.call(message, QDBus::Block, self->m_options.answerMs);
        }
        // 出错时设好 result。只记错误名，不记参数。
        bool failed(const QDBusMessage& reply, qsizetype values)
        {
            if (reply.type() == QDBusMessage::ReplyMessage) {
                if (reply.arguments().size() >= values) return false;
                qWarning("Secret service sent an unexpected reply");
                result = rejected();
                return true;
            }
            const auto error = reply.errorName();
            if (error == u"org.freedesktop.DBus.Error.ServiceUnknown" || error == u"org.freedesktop.DBus.Error.NameHasNoOwner"
                || error == u"org.freedesktop.DBus.Error.Disconnected" || error.startsWith(u"org.freedesktop.DBus.Error.Spawn"))
                result = noService();
            else if (error == u"org.freedesktop.DBus.Error.NoReply" || error == u"org.freedesktop.DBus.Error.Timeout"
                || error == u"org.freedesktop.DBus.Error.TimedOut")
                result = owned() ? timeout() : lost();
            else if (error == u"org.freedesktop.Secret.Error.IsLocked")
                result = locked();
            else
                result = rejected();
            qWarning("Secret service call failed (%ls: %s, %ls)", qUtf16Printable(last), result.code, qUtf16Printable(error));
            return true;
        }
        bool owned() const
        {
            const auto reply = bus.call(QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s,
                u"org.freedesktop.DBus"_s, u"NameHasOwner"_s) << kService, QDBus::Block, 1000);
            return reply.type() == QDBusMessage::ReplyMessage && reply.arguments().value(0).toBool();
        }
        QVariant property(const QString& path, const QString& interface, const QString& name)
        {
            const auto reply = send(path, u"org.freedesktop.DBus.Properties"_s, u"Get"_s, {kPrefix + interface, name});
            return failed(reply, 1) ? QVariant() : reply.arguments().first().value<QDBusVariant>().variant();
        }
        bool search(const Attributes& attributes, QStringList& open, QStringList& shut)
        {
            const auto reply = call(kRoot, u"Service"_s, u"SearchItems"_s, {QVariant::fromValue(attributes)});
            if (failed(reply, 2)) return false;
            for (const auto& path : qdbus_cast<QList<QDBusObjectPath>>(reply.arguments()[0])) open << path.path();
            for (const auto& path : qdbus_cast<QList<QDBusObjectPath>>(reply.arguments()[1])) shut << path.path();
            return true;
        }
        std::optional<QString> alias()
        {
            const auto reply = call(kRoot, u"Service"_s, u"ReadAlias"_s, {u"default"_s});
            if (failed(reply, 1)) return {};
            return reply.arguments().first().value<QDBusObjectPath>().path();
        }
        // 可用的默认集合。没有或锁着时设好 result。
        std::optional<QString> defaultCollection()
        {
            const auto path = alias();
            if (!path) return {};
            if (*path == u"/") { result = noCollection(); return {}; }
            const auto shut = property(*path, u"Collection"_s, u"Locked"_s);
            if (!shut.isValid()) return {};
            if (shut.toBool()) { result = locked(); return {}; }
            return path;
        }
        bool open()
        {
            for (int attempt = 0; attempt < 8; ++attempt) {
                const Exchange exchange;
                const auto start = [&](const QString& algorithm, const QVariant& input) {
                    return call(kRoot, u"Service"_s, u"OpenSession"_s, {algorithm, QVariant::fromValue(QDBusVariant(input))});
                };
                auto reply = start(u"dh-ietf1024-sha256-aes128-cbc-pkcs7"_s, exchange.publicKey());
                const bool plain = reply.type() == QDBusMessage::ErrorMessage && reply.errorName() == u"org.freedesktop.DBus.Error.NotSupported";
                if (plain) {
                    static std::atomic<bool> told {false};
                    if (!told.exchange(true)) qInfo("Secret service offers no encrypted session, using a plain one");
                    reply = start(u"plain"_s, QString());
                }
                if (failed(reply, 2)) return false;
                session = reply.arguments()[1].value<QDBusObjectPath>().path();
                if (plain) return true;
                if (const auto agreed = exchange.key(reply.arguments()[0].value<QDBusVariant>().variant().toByteArray())) {
                    key = *agreed;
                    if (key.isEmpty()) result = rejected();
                    return !key.isEmpty();
                }
                call(session, u"Session"_s, u"Close"_s, {});
                session.clear();
            }
            result = rejected();
            return false;
        }
        // 后台操作遇到需要用户确认的情况：撤掉提示，交给调用方决定。
        bool wantsPrompt(const QVariant& value)
        {
            const auto path = value.value<QDBusObjectPath>().path();
            if (path.isEmpty() || path == u"/") return false;
            call(path, u"Prompt"_s, u"Dismiss"_s, {});
            result = locked();
            return true;
        }
        bool prompt(const QString& path)
        {
            if (path.isEmpty() || path == u"/") { result = ok(); return true; }
            PromptWait wait;
            QDBusServiceWatcher watcher(kService, bus, QDBusServiceWatcher::WatchForUnregistration);
            QObject::connect(&watcher, &QDBusServiceWatcher::serviceUnregistered, &wait, [&wait] {
                wait.end = PromptWait::End::Lost;
                wait.loop.quit();
            });
            if (!bus.connect(kService, path, kPrefix + u"Prompt"_s, u"Completed"_s, &wait, SLOT(completed(bool,QDBusVariant)))) return false;
            if (failed(call(path, u"Prompt"_s, u"Prompt"_s, {QString()}), 0)) return false;
            QTimer::singleShot(self->m_options.promptMs, &wait.loop, &QEventLoop::quit);
            if (wait.end == PromptWait::End::Timeout) wait.loop.exec();
            using End = PromptWait::End;
            result = wait.end == End::Done ? ok() : wait.end == End::Dismissed ? dismissed() : wait.end == End::Lost ? lost() : timeout();
            return wait.end == End::Done;
        }
    };

    void set(const Support& now)
    {
        {
            QMutexLocker lock(&m_mutex);
            // 单个键不存在、请求被拒都不改变服务是否可用。
            const auto next = now.state == State::Ready ? ok() : now;
            if (m_support.state == next.state && !qstrcmp(m_support.code, next.code)) return;
            m_support = next;
        }
        QMetaObject::invokeMethod(this, &Backend::supportChanged, Qt::QueuedConnection);
    }
    // 服务可能在第一次使用时才由总线启动，因此可启动的也算有。
    void probe()
    {
        const auto ask = [&](const QString& method) {
            const auto reply = QDBusConnection(m_name).call(QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s,
                u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s, method), QDBus::Block, kProbeMs);
            return reply.arguments().value(0).toStringList().contains(kService);
        };
        set(ask(u"ListNames"_s) || ask(u"ListActivatableNames"_s) ? ok() : noService());
    }

    const SecretServiceOptions m_options;
    QString m_name;
    mutable QMutex m_mutex;
    Support m_support = noService();
};
}

std::unique_ptr<SecretStore> makeSecretService(SecretServiceOptions options)
{
    return std::make_unique<SecretService>(std::move(options));
}
}
#include "SecretService.moc"
