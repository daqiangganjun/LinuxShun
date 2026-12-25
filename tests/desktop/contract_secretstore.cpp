// SecretStore 的契约测试。替身服务在私有总线上实现 org.freedesktop.secrets，不接触用户的密钥环。
#include "common/SecretService.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>

#include <map>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

struct FakeSecret {
    QDBusObjectPath session;
    QByteArray parameters, value;
    QString contentType;
};
Q_DECLARE_METATYPE(FakeSecret)
static QDBusArgument& operator<<(QDBusArgument& a, const FakeSecret& s)
{
    a.beginStructure();
    a << s.session << s.parameters << s.value << s.contentType;
    a.endStructure();
    return a;
}
static const QDBusArgument& operator>>(const QDBusArgument& a, FakeSecret& s)
{
    a.beginStructure();
    a >> s.session >> s.parameters >> s.value >> s.contentType;
    a.endStructure();
    return a;
}
using Attributes = QMap<QString, QString>;

namespace {
QStringList logged;
void remember(QtMsgType, const QMessageLogContext&, const QString& text) { logged << text; }

const auto kPrime = "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD"
                    "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
                    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE65381FFFFFFFFFFFFFFFF";
const unsigned char* bytes(const QByteArray& b) { return reinterpret_cast<const unsigned char*>(b.constData()); }

QByteArray crypt(bool encrypt, const QByteArray& key, const QByteArray& iv, const QByteArray& data)
{
    auto* const context = EVP_CIPHER_CTX_new();
    QByteArray out(data.size() + 16, '\0');
    int a = 0, b = 0;
    EVP_CipherInit_ex(context, EVP_aes_128_cbc(), nullptr, bytes(key), bytes(iv), encrypt);
    EVP_CipherUpdate(context, reinterpret_cast<unsigned char*>(out.data()), &a, bytes(data), int(data.size()));
    const bool good = EVP_CipherFinal_ex(context, reinterpret_cast<unsigned char*>(out.data()) + a, &b) == 1;
    EVP_CIPHER_CTX_free(context);
    out.truncate(good ? a + b : 0);
    return out;
}

// 密钥交换的服务端，HKDF 用 OpenSSL 自带的实现，与被测代码相互印证。
// weak：凑出以零开头的共享密钥。与 ksecretd 一样不把开头的零算进去。
QByteArray agree(const QByteArray& theirs, QByteArray& ours, bool weak)
{
    BIGNUM *p = nullptr, *g = BN_new(), *x = BN_new(), *y = BN_new(), *s = BN_new();
    BN_CTX* const context = BN_CTX_new();
    BN_hex2bn(&p, kPrime);
    BN_set_word(g, 2);
    BIGNUM* const other = BN_bin2bn(bytes(theirs), int(theirs.size()), nullptr);
    BN_rand(x, 1000, BN_RAND_TOP_ANY, BN_RAND_BOTTOM_ANY);
    BN_mod_exp(s, other, x, p, context);
    BN_mod_exp(y, g, x, p, context);
    while (weak && BN_num_bytes(s) == 128) { // 指数加一只要一次乘法，重新求幂要几百毫秒，会超过应答时限
        BN_mod_mul(s, s, other, p, context);
        BN_mod_mul(y, y, g, p, context);
    }
    ours.resize(BN_num_bytes(y));
    BN_bn2bin(y, reinterpret_cast<unsigned char*>(ours.data()));
    QByteArray shared(BN_num_bytes(s), '\0'), key(16, '\0');
    BN_bn2bin(s, reinterpret_cast<unsigned char*>(shared.data()));
    EVP_KDF* const kdf = EVP_KDF_fetch(nullptr, "HKDF", nullptr);
    EVP_KDF_CTX* const derive = EVP_KDF_CTX_new(kdf);
    char digest[] = "SHA256";
    const OSSL_PARAM parameters[] {OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest, 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, shared.data(), size_t(shared.size())), OSSL_PARAM_construct_end()};
    EVP_KDF_derive(derive, reinterpret_cast<unsigned char*>(key.data()), 16, parameters);
    EVP_KDF_CTX_free(derive);
    EVP_KDF_free(kdf);
    for (auto* n : {p, g, x, y, s, other}) BN_free(n);
    BN_CTX_free(context);
    return key;
}

class FakeService final : public QDBusVirtualObject {
public:
    struct Item {
        Attributes attributes;
        QString label;
        QByteArray value;
    };
    enum class User { Accepts, Cancels, Ignores };
    std::map<QString, Item> items;
    bool encrypted = true, locked = false, hasCollection = true, hang = false, dieOnRead = false;
    User user = User::Accepts;
    int prompts = 0;
    int weakKeys = 0; // 接下来几次交换凑出以零开头的共享密钥
    int sessions = 0, oddKeys = 0; // 收到的公钥有几个以 0xff 或零开头
    QByteArray lastOnBus; // 总线上传的密文
    QString contentType;

    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& m, const QDBusConnection& bus) override
    {
        const auto kind = m.interface().section(u'.', -1) + u'.' + m.member();
        const auto args = m.arguments();
        const auto none = QVariant::fromValue(QDBusObjectPath(u"/"_s));
        const auto reply = [&](const QVariantList& values) { bus.send(m.createReply(values)); return true; };
        if (hang) return true;
        if (kind == u"Service.OpenSession") {
            const auto algorithm = args[0].toString();
            const auto path = u"/org/freedesktop/secrets/session/%1"_s.arg(++m_serial);
            if (algorithm == u"plain") {
                m_keys[path] = {};
                return reply({QVariant::fromValue(QDBusVariant(QString())), QVariant::fromValue(QDBusObjectPath(path))});
            }
            if (!encrypted) return bus.send(m.createErrorReply(u"org.freedesktop.DBus.Error.NotSupported"_s, u"no"_s));
            QByteArray ours;
            const auto theirs = args[1].value<QDBusVariant>().variant().toByteArray();
            ++sessions;
            oddKeys += theirs.startsWith('\xff') || theirs.startsWith('\0');
            m_keys[path] = agree(theirs, ours, weakKeys > 0);
            weakKeys = qMax(0, weakKeys - 1);
            return reply({QVariant::fromValue(QDBusVariant(ours)), QVariant::fromValue(QDBusObjectPath(path))});
        }
        if (kind == u"Session.Close") { m_keys.erase(m.path()); return reply({}); }
        if (kind == u"Service.SearchItems") {
            const auto wanted = qdbus_cast<Attributes>(args[0]);
            QList<QDBusObjectPath> open, shut;
            for (const auto& [path, item] : items) {
                bool match = true;
                for (auto it = wanted.begin(); it != wanted.end(); ++it) match &= item.attributes.value(it.key()) == it.value();
                if (match) (locked ? shut : open) << QDBusObjectPath(path);
            }
            return reply({QVariant::fromValue(open), QVariant::fromValue(shut)});
        }
        if (kind == u"Service.ReadAlias")
            return reply({hasCollection ? QVariant::fromValue(QDBusObjectPath(u"/org/freedesktop/secrets/collection/login"_s)) : none});
        if (kind == u"Service.Unlock") {
            if (!locked) return reply({args[0], none});
            return reply({QVariant::fromValue(QList<QDBusObjectPath>()), newPrompt()});
        }
        if (kind == u"Service.CreateCollection") return reply({none, newPrompt()});
        if (kind == u"Prompt.Prompt") {
            ++prompts;
            reply({});
            if (user == User::Ignores) return true;
            if (user == User::Accepts) { locked = false; hasCollection = true; }
            auto signal = QDBusMessage::createSignal(m.path(), u"org.freedesktop.Secret.Prompt"_s, u"Completed"_s);
            signal << (user == User::Cancels) << QVariant::fromValue(QDBusVariant(none));
            return bus.send(signal);
        }
        if (kind == u"Prompt.Dismiss") return reply({});
        if (kind == u"Properties.Get") {
            if (args[1].toString() == u"Locked") return reply({QVariant::fromValue(QDBusVariant(locked))});
            return reply({QVariant::fromValue(QDBusVariant(QVariant::fromValue(items[m.path()].attributes)))});
        }
        const auto opened = [&](const QVariant& value) {
            const auto secret = qdbus_cast<FakeSecret>(value);
            const auto key = m_keys[secret.session.path()];
            lastOnBus = secret.value;
            contentType = secret.contentType;
            return key.isEmpty() ? secret.value : crypt(false, key, secret.parameters, secret.value);
        };
        if (kind == u"Collection.CreateItem") {
            const auto properties = qdbus_cast<QVariantMap>(args[0]);
            const auto path = u"/org/freedesktop/secrets/collection/login/%1"_s.arg(++m_serial);
            items[path] = {qdbus_cast<Attributes>(properties[u"org.freedesktop.Secret.Item.Attributes"_s]),
                properties[u"org.freedesktop.Secret.Item.Label"_s].toString(), opened(args[1])};
            return reply({QVariant::fromValue(QDBusObjectPath(path)), none});
        }
        if (kind == u"Item.SetSecret") { items[m.path()].value = opened(args[0]); return reply({}); }
        if (kind == u"Item.Delete") { items.erase(m.path()); return reply({none}); }
        if (kind == u"Item.GetSecret") {
            if (dieOnRead) { QDBusConnection::disconnectFromBus(u"fake"_s); return true; }
            const auto session = args[0].value<QDBusObjectPath>();
            const auto key = m_keys[session.path()];
            const QByteArray iv = key.isEmpty() ? QByteArray() : QByteArray(16, 'v');
            const auto value = items[m.path()].value;
            return reply({QVariant::fromValue(FakeSecret {session, iv, key.isEmpty() ? value : crypt(true, key, iv, value), contentType})});
        }
        return false;
    }

private:
    QVariant newPrompt() { return QVariant::fromValue(QDBusObjectPath(u"/org/freedesktop/secrets/prompt/%1"_s.arg(++m_serial))); }
    int m_serial = 0;
    std::map<QString, QByteArray> m_keys;
};
}

class SecretStoreContract : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    QProcess m_daemon;
    QString m_address;
    std::unique_ptr<FakeService> m_fake;
    std::unique_ptr<SecretStore> m_store;
    Support m_result;

    // 被测方法会阻塞，按约定放在工作线程，替身在本线程应答。
    template<class F> auto run(F f)
    {
        std::optional<decltype(f())> value;
        std::unique_ptr<QThread> thread(QThread::create([&] { value = f(); }));
        thread->start();
        while (!thread->isFinished()) QTest::qWait(2);
        thread->wait();
        return *value;
    }
    bool write(const QString& key, const QByteArray& value) { return run([&] { return m_store->write(key, value, m_result); }); }
    std::optional<QByteArray> read(const QString& key) { return run([&] { return m_store->read(key, m_result); }); }
    QStringList keys(const QString& prefix) { return run([&] { return m_store->keys(prefix, m_result); }); }
    bool unlock() { return run([&] { return m_store->unlock(m_result); }); }
    void expect(State state, const char* code) const
    {
        QCOMPARE(m_result.state, state);
        QCOMPARE(QByteArray(m_result.code), QByteArray(code));
        QCOMPARE(m_result.reason.isEmpty(), state == State::Ready);
    }
    void serve()
    {
        auto bus = QDBusConnection::connectToBus(m_address, u"fake"_s);
        QVERIFY2(bus.isConnected(), qPrintable(bus.lastError().message()));
        QVERIFY(bus.registerVirtualObject(u"/org/freedesktop/secrets"_s, m_fake.get(), QDBusConnection::SubPath));
        QVERIFY(bus.registerService(u"org.freedesktop.secrets"_s));
    }

private slots:
    void initTestCase()
    {
        qDBusRegisterMetaType<FakeSecret>();
        qDBusRegisterMetaType<Attributes>();
        QVERIFY(m_home.isValid());
        qputenv("HOME", m_home.path().toUtf8());
        // 没有服务目录：不会自动启动系统里真实的密钥服务。
        QFile config(m_home.filePath(u"bus.conf"_s));
        QVERIFY(config.open(QIODevice::WriteOnly));
        // 抽象地址不受套接字路径 108 字节的限制，总线仍只认同一个用户。
        config.write("<busconfig><type>session</type><listen>unix:abstract=linuxshun-secrets-" + QByteArray::number(QCoreApplication::applicationPid())
            + "</listen><policy context=\"default\"><allow send_destination=\"*\" eavesdrop=\"true\"/><allow eavesdrop=\"true\"/>"
              "<allow own=\"*\"/></policy></busconfig>");
        config.close();
        m_daemon.start(u"dbus-daemon"_s, {u"--nofork"_s, u"--print-address=1"_s, u"--config-file="_s + config.fileName()});
        QVERIFY(m_daemon.waitForStarted() && m_daemon.waitForReadyRead(5000));
        m_address = QString::fromUtf8(m_daemon.readLine()).trimmed();
        logged.clear();
        qInstallMessageHandler(remember);
    }
    void init()
    {
        m_fake = std::make_unique<FakeService>();
        serve();
        m_store = makeSecretService({m_address, 400, 1500});
    }
    void cleanup()
    {
        m_store.reset();
        QDBusConnection::disconnectFromBus(u"fake"_s);
        m_fake.reset();
    }
    void cleanupTestCase()
    {
        qInstallMessageHandler(nullptr);
        m_daemon.terminate();
        QVERIFY(m_daemon.waitForFinished(3000));
    }

    void readWriteDelete_data()
    {
        QTest::addColumn<bool>("encrypted");
        QTest::newRow("dh") << true;
        QTest::newRow("plain") << false;
    }
    void readWriteDelete()
    {
        QFETCH(bool, encrypted);
        m_fake->encrypted = encrypted;
        QCOMPARE(m_store->support().state, State::Ready);
        QVERIFY(!read(u"plugin/a/token"_s));
        expect(State::Ready, "not-found");
        const QList<QByteArray> values {"plain-secret-7f3a", QByteArray("密码 🔑"), QByteArray("\0\xff\x01\0z", 5), QByteArray(5000, 'x')};
        for (const auto& value : values) {
            QVERIFY2(write(u"plugin/a/token"_s, value), m_result.code);
            expect(State::Ready, "ok");
            QCOMPARE(m_fake->items.size(), 1u); // 更新原条目，不越存越多
            QCOMPARE(m_fake->items.begin()->second.value, value);
            QCOMPARE(m_fake->lastOnBus == value, !encrypted);
            const auto back = read(u"plugin/a/token"_s);
            expect(State::Ready, "ok");
            QCOMPARE(back.value_or(QByteArray()), value);
        }
        QVERIFY(write(u"plugin/a/token"_s, {}));
        QVERIFY(m_fake->items.empty());
        QVERIFY(write(u"plugin/a/token"_s, {})); // 本来就没有也算成功
        QVERIFY(!read(u"plugin/a/token"_s));
        expect(State::Ready, "not-found");
        QCOMPARE(m_fake->prompts, 0);
    }
    // ksecretd 在两种少见的情况下算出不同的密钥，合起来约每 170 次一次：都要避开。
    void unluckyKeys()
    {
        QVERIFY(write(u"share/nas"_s, "v"));
        m_fake->weakKeys = 2;
        m_fake->sessions = 0;
        QCOMPARE(read(u"share/nas"_s).value_or(QByteArray()), QByteArray("v"));
        QCOMPARE(m_fake->sessions, 3);
        m_fake->weakKeys = 1;
        QVERIFY(write(u"share/nas"_s, "w"));
        QCOMPARE(m_fake->items.begin()->second.value, QByteArray("w"));
        const int failed = run([&] {
            int count = 0;
            for (int i = 0; i < 1000; ++i) count += m_store->read(u"share/nas"_s, m_result) != QByteArray("w");
            return count;
        });
        QCOMPARE(failed, 0);
        QCOMPARE(m_fake->oddKeys, 0);
    }
    void storedFormat()
    {
        QVERIFY(write(u"share/nas:1445"_s, "x"));
        const auto& item = m_fake->items.begin()->second;
        const Attributes fixed {{u"application"_s, u"linuxshun"_s}, {u"key"_s, u"share/nas:1445"_s}};
        QCOMPARE(item.attributes, fixed);
        QCOMPARE(item.label, u"LinuxShun 网络共享 nas:1445"_s);
    }
    void keysByPrefix()
    {
        for (const auto* key : {u"plugin/b/two", u"plugin/a/one", u"backup/password"}) QVERIFY(write(QString(key), "v"));
        m_fake->items[u"/org/freedesktop/secrets/collection/login/other"_s] = {{{u"application"_s, u"someone"_s}, {u"key"_s, u"plugin/c"_s}}, {}, "z"};
        QCOMPARE(keys(u"plugin/"_s), QStringList({u"plugin/a/one"_s, u"plugin/b/two"_s}));
        expect(State::Ready, "ok");
        QCOMPARE(keys(u"none/"_s), QStringList());
        expect(State::Ready, "ok");
    }
    void lockedNeverPrompts()
    {
        QVERIFY(write(u"sync/key"_s, "v"));
        m_fake->locked = true;
        QVERIFY(!read(u"sync/key"_s));
        expect(State::NeedsConsent, "locked");
        QVERIFY(!read(u"sync/absent"_s)); // 锁着时不能说成没有
        expect(State::NeedsConsent, "locked");
        QVERIFY(!write(u"sync/key"_s, "w"));
        expect(State::NeedsConsent, "locked");
        QVERIFY(!write(u"sync/new"_s, "w"));
        expect(State::NeedsConsent, "locked");
        QCOMPARE(keys(u"sync/"_s), QStringList({u"sync/key"_s}));
        expect(State::NeedsConsent, "locked");
        QCOMPARE(m_fake->prompts, 0);
        QCOMPARE(m_store->support().state, State::NeedsConsent);

        m_fake->user = FakeService::User::Cancels;
        QVERIFY(!unlock());
        expect(State::NeedsConsent, "dismissed");
        m_fake->user = FakeService::User::Ignores;
        QVERIFY(!unlock());
        expect(State::Failed, "timeout");
        m_fake->user = FakeService::User::Accepts;
        QVERIFY(unlock());
        expect(State::Ready, "ok");
        QCOMPARE(m_fake->prompts, 3);
        QCOMPARE(read(u"sync/key"_s).value_or(QByteArray()), QByteArray("v"));
    }
    void noDefaultCollection()
    {
        m_fake->hasCollection = false;
        QVERIFY(!write(u"backup/password"_s, "v"));
        expect(State::NeedsConsent, "no-collection");
        QCOMPARE(m_fake->prompts, 0);
        QVERIFY(unlock());
        QVERIFY(write(u"backup/password"_s, "v"));
    }
    void serviceMissingAndBack()
    {
        QSignalSpy changed(m_store.get(), &Backend::supportChanged);
        QVERIFY(QDBusConnection(u"fake"_s).unregisterService(u"org.freedesktop.secrets"_s));
        QTRY_COMPARE(m_store->support().state, State::Unsupported);
        QVERIFY(!read(u"a"_s));
        expect(State::Unsupported, "no-service");
        QVERIFY(!write(u"a"_s, "v"));
        expect(State::Unsupported, "no-service");
        QVERIFY(QDBusConnection(u"fake"_s).registerService(u"org.freedesktop.secrets"_s));
        QTRY_COMPARE(m_store->support().state, State::Ready);
        QVERIFY(changed.count() >= 2);
        QVERIFY(write(u"a"_s, "v"));
    }
    void serviceDiesMidway()
    {
        QVERIFY(write(u"a"_s, "v"));
        m_fake->dieOnRead = true;
        QVERIFY(!read(u"a"_s));
        expect(State::Failed, "service-lost");
        m_fake->dieOnRead = false;
        serve();
        QCOMPARE(read(u"a"_s).value_or(QByteArray()), QByteArray("v"));
    }
    void serviceHangs()
    {
        m_fake->hang = true;
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!read(u"a"_s));
        expect(State::Failed, "timeout");
        QVERIFY(timer.elapsed() < 2000);
    }
    // 放在最后：前面写过的内容既不在日志里，也不在磁盘上。
    void nothingLeaks()
    {
        QVERIFY(write(u"plugin/a/token"_s, "plain-secret-7f3a"));
        QVERIFY(!logged.join(u'\n').contains(u"plain-secret-7f3a"));
        QVERIFY(!logged.join(u'\n').contains(u"密码"));
        QCOMPARE(logged.filter(u"offers no encrypted session"_s).size(), 1);
        QDirIterator files(m_home.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            QFile file(files.next());
            if (file.open(QIODevice::ReadOnly)) QVERIFY(!file.readAll().contains("plain-secret-7f3a"));
        }
    }
};
QTEST_GUILESS_MAIN(SecretStoreContract)
#include "contract_secretstore.moc"
