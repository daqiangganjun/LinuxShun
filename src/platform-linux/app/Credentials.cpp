#include "Credentials.h"
#include "BackupSecrets.h"
#include "Secrets.h"
#include "Settings.h"
#include "Vault.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QMutex>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QWaitCondition>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>

using namespace Qt::StringLiterals;
namespace ws::credentials {
namespace {
using namespace std::chrono_literals;
using desktop::State;
using desktop::Support;
using Values = backupsecrets::Values; // "<插件标识>/<设置项>"：密码

const Support kReady {State::Ready, "ok", {}};
const Support kSlow {State::Failed, "timeout", {}};
thread_local Support result = kReady;
thread_local bool missing = false, interactive = false, asked = false;
std::atomic<bool> quitting {false};
QMutex mutex; // 以下各项
QString root;
// 一次应用设置会连着读十几个字段，短时间内只问一次密码服务。
struct {
    Values values;
    Support state;
    QDeadlineTimer until;
} cache;
enum Part { Plugins = 1, OwnPassword = 2, SyncKey = 4 };
int blocked = 0; // 哪些保存过的内容读不到，供设置页提示
int absent = 0; // 哪些读取时还没有密码服务，不提示，等它出现
Support reason;

QString base()
{
    QMutexLocker lock(&mutex);
    return vault::prefix(Settings::filePath() + root);
}
void forget()
{
    QMutexLocker lock(&mutex);
    cache.until = {};
}
void settle(const Support& state, bool absent = false)
{
    result = state;
    missing = absent || !qstrcmp(state.code, "not-found");
}
QString explain(const Support& state);
std::atomic<Monitor*> monitor {nullptr};
void note(Part part, const Support& state)
{
    const bool none = state.state == State::Unsupported, bad = !none && state.state != State::Ready;
    bool before, now, sync;
    {
        QMutexLocker lock(&mutex);
        before = blocked | absent;
        sync = part == SyncKey && ((blocked | absent) & SyncKey) && !bad && !none;
        blocked = bad ? blocked | part : blocked & ~part;
        absent = none ? absent | part : absent & ~part;
        if (bad) reason = state;
        now = blocked | absent;
    }
    if (!before && !now) return;
    QMetaObject::invokeMethod(qApp, [recovered = before && !now, sync] {
        if (auto* const watching = monitor.load()) {
            emit watching->changed();
            if (recovered) emit watching->readable();
            if (sync) emit watching->syncReadable();
        }
    }, Qt::QueuedConnection);
}

// 加上“必要时请用户解锁”。
class Session {
    vault::Vault store;
    template<class F> auto with(F operation, Support& s)
    {
        auto value = operation();
        if (s.state != State::NeedsConsent || !interactive || asked) return value;
        asked = true;
        if (unlock(s)) value = operation();
        return value;
    }

public:
    // 用户可能很久才回应，退出程序时不能跟着等。
    bool unlock(Support& s)
    {
        bool opened = false;
        const std::unique_ptr<QThread> thread(QThread::create([&] { opened = store.unlock(s); }));
        thread->start();
        while (!thread->wait(200))
            if (quitting) thread->quit();
        return opened;
    }
    std::optional<QByteArray> read(const QString& key, Support& s) { return with([&] { return store.read(key, s); }, s); }
    bool write(const QString& key, const QByteArray& value, Support& s) { return with([&] { return store.write(key, value, s); }, s); }
    QStringList keys(const QString& prefix, Support& s) { return with([&] { return store.keys(prefix, s); }, s); }
};

struct Answer {
    Values values;
    Support state = kReady;
};
// 密码服务会阻塞，界面线程只等有限的时间。kept 收下结果；等不及时先收下“没有应答”，真正的结果到了再收一次。
Answer ask(std::function<Answer()> job, std::function<void(const Answer&)> kept)
{
    if (QThread::currentThread() != qApp->thread()) {
        const auto answer = job();
        kept(answer);
        return answer;
    }
    struct Pending {
        QMutex mutex;
        QWaitCondition arrived;
        std::optional<Answer> answer;
    };
    const auto pending = std::make_shared<Pending>();
    QThreadPool::globalInstance()->start([=] {
        const auto answer = job();
        QMutexLocker lock(&pending->mutex);
        pending->answer = answer;
        kept(answer);
        pending->arrived.wakeAll();
    });
    QMutexLocker lock(&pending->mutex);
    const QDeadlineTimer limit(1500ms);
    while (!pending->answer && pending->arrived.wait(&pending->mutex, limit)) {}
    if (pending->answer) return *pending->answer;
    const Answer slow {{}, kSlow};
    kept(slow);
    return slow;
}
Answer load(const QString& prefix)
{
    Answer answer;
    Session session;
    const auto start = prefix + u"plugin/";
    const auto keys = session.keys(start, answer.state);
    if (answer.state.state != State::Ready) return answer;
    for (const auto& key : keys) {
        if (const auto value = session.read(key, answer.state)) answer.values.insert(key.mid(start.size()), QString::fromUtf8(*value));
        if (answer.state.state != State::Ready) return {{}, answer.state};
    }
    answer.state = kReady;
    return answer;
}
void keep(const Answer& answer)
{
    const bool ok = answer.state.state == State::Ready;
    if (!ok) qWarning("Saved passwords are unavailable (%s)", answer.state.code);
    {
        QMutexLocker lock(&mutex);
        cache.values = answer.values;
        cache.state = answer.state;
        cache.until = QDeadlineTimer(ok ? 10s : answer.state.state == State::Failed ? 30s : 3s);
    }
    note(Plugins, answer.state);
}
Values saved(bool fresh = false)
{
    if (!fresh) {
        QMutexLocker lock(&mutex);
        if (!cache.until.hasExpired()) {
            settle(cache.state);
            return cache.values;
        }
    }
    const auto answer = ask([prefix = base()] { return load(prefix); }, keep);
    settle(answer.state);
    return answer.values;
}
bool put(const QString& name, const QString& value)
{
    const auto answer = ask([key = base() + u"plugin/" + name, value] {
        Answer done;
        Session().write(key, value.toUtf8(), done.state);
        return done;
    }, [=](const Answer& done) {
        if (done.state.state != State::Ready) return;
        {
            QMutexLocker lock(&mutex);
            if (cache.state.state != State::Ready) cache.until = {};
            else if (value.isEmpty()) cache.values.remove(name);
            else cache.values.insert(name, value);
        }
        note(Plugins, done.state);
    });
    settle(answer.state);
    return answer.state.state == State::Ready;
}
// 用户发起的操作逐个进行，退出时等正在写的那一个完成。
void inBackground(QObject* context, std::function<void()> job, std::function<void(QString)> done, bool mayAsk = true)
{
    static QPointer<QThreadPool> pool;
    if (!pool) {
        pool = new QThreadPool(qApp);
        pool->setMaxThreadCount(1);
    }
    pool->start([self = QPointer(context), job = std::move(job), done = std::move(done), mayAsk] {
        const Interactive user(mayAsk);
        job();
        QMetaObject::invokeMethod(qApp, [self, done, why = problem()] { if (self) done(why); });
    });
}
}

Status status()
{
    switch (result.state) {
    case State::Ready: return missing ? Status::Missing : Status::Ready;
    case State::NeedsConsent: return Status::Locked;
    case State::Unsupported: return Status::Unavailable;
    case State::Failed: break;
    }
    return Status::Failed;
}
QString problem() { return explain(result); }
namespace {
QString explain(const Support& result)
{
    const auto tr = [](const char* words) { return QCoreApplication::translate("ws::credentials", words); };
    const QByteArrayView code(result.code);
    if (result.state == State::Ready) return {};
    if (code == "dismissed") return tr("没有解锁系统密码保管服务，这次没有读取或保存密码。");
    if (code == "no-collection") return tr("系统密码保管服务里还没有密码库，请先新建一个。");
    if (result.state == State::NeedsConsent) return tr("系统密码保管服务已锁定，请先解锁。");
    if (result.state == State::Unsupported)
        return tr("没有找到系统密码保管服务，密码不会保存。请安装并启用 KDE 钱包、GNOME 密钥环或 KeePassXC 中的一个。");
    if (code == "rejected") return tr("系统密码保管服务拒绝了这次操作，请检查它的设置和访问权限。");
    return tr("系统密码保管服务没有应答，请稍后重试。");
}
}

Interactive::Interactive(bool on)
{
    static std::once_flag once;
    std::call_once(once, [] {
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] { quitting = true; }, Qt::DirectConnection);
    });
    interactive = on;
    asked = false;
}
Interactive::~Interactive() { interactive = false; }

void save(QObject* context, const QString& plugin, const QString& key, const QString& value, std::function<void(QString)> done)
{
    inBackground(context, [=] { plugin::secrets::write(plugin, key, value); }, std::move(done));
}

Monitor* Monitor::instance()
{
    if (!monitor) monitor = new Monitor(qApp);
    return monitor;
}
Monitor::Monitor(QObject* parent) : QObject(parent)
{
    // 密码服务启动、换了提供者，或者在别处解锁之后，不用用户再点。
    auto* const pause = new QTimer(this);
    pause->setSingleShot(true);
    pause->setInterval(400);
    connect(pause, &QTimer::timeout, this, [this] { look(); });
    connect(this, &Monitor::serviceChanged, pause, [this, pause] {
        QMutexLocker lock(&mutex);
        if ((blocked | absent) && !m_busy) pause->start();
    });
    const auto name = u"org.freedesktop.secrets"_s;
    auto bus = QDBusConnection::sessionBus();
    connect(new QDBusServiceWatcher(name, bus, QDBusServiceWatcher::WatchForOwnerChange, this),
        &QDBusServiceWatcher::serviceRegistered, this, &Monitor::serviceChanged);
    bus.connect(name, u"/org/freedesktop/secrets"_s, u"org.freedesktop.Secret.Service"_s, u"CollectionChanged"_s,
        this, SIGNAL(serviceChanged()));
}
Monitor::~Monitor() { monitor = nullptr; }
QString Monitor::problem() const
{
    QMutexLocker lock(&mutex);
    return blocked ? explain(reason) : QString();
}
bool Monitor::locked() const
{
    QMutexLocker lock(&mutex);
    return blocked && reason.state == State::NeedsConsent;
}
void Monitor::look(bool interactive)
{
    m_busy = m_busy || interactive;
    inBackground(this, [interactive, sync = m_sync] {
        Support state;
        if (interactive && !Session().unlock(state)) return note(Plugins, state);
        if (sync) vault::Vault().usable(state);
        note(SyncKey, sync ? state : kReady);
        backupsecrets::hasPassword();
        saved(true);
    }, [this, interactive](const QString&) {
        if (interactive) m_busy = false;
        emit changed();
    }, false);
}
void Monitor::unlock()
{
    if (m_busy) return;
    look(true);
    emit changed();
}
void Monitor::setSyncEnabled(bool on)
{
    if (std::exchange(m_sync, on) != on) look();
}
}

namespace ws::plugin::secrets {
QString target(const QString& id, const QString& key) { return id + u'/' + key; }
bool write(const QString& id, const QString& key, const QString& value) { return credentials::put(target(id, key), value); }
std::optional<QString> read(const QString& id, const QString& key)
{
    const auto map = credentials::saved();
    if (const auto found = map.find(target(id, key)); found != map.end()) return *found;
    if (credentials::problem().isEmpty()) credentials::settle(credentials::kReady, true);
    return {};
}
bool remove(const QString& id, const QString& key) { return write(id, key, {}); }
QStringList keysOf(const QString& id)
{
    QStringList list;
    for (const auto& key : credentials::saved().keys())
        if (key.startsWith(id + u'/')) list << key.mid(id.size() + 1);
    return list;
}
int removeAll(const QString& id)
{
    int count = 0;
    for (const auto& key : keysOf(id)) count += remove(id, key);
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
QString passwordKey() { return credentials::base() + u"backup/password"; }
struct Own {
    QByteArray salt;
    QString password;
};
std::optional<Own> own()
{
    credentials::Support state;
    const auto blob = credentials::Session().read(passwordKey(), state);
    credentials::settle(state);
    credentials::note(credentials::OwnPassword, state);
    if (!blob) return {};
    const auto split = blob->indexOf(':');
    Own found {QByteArray::fromBase64(blob->first(std::max<qsizetype>(0, split))), QString::fromUtf8(blob->sliced(split + 1))};
    if (split > 0 && found.salt.size() == kSaltBytes && !found.password.isEmpty()) return found;
    credentials::settle({credentials::State::Failed, "rejected", {}});
    return {};
}
}
Values read() { return credentials::saved(true); }
// 全部写入，否则把已经写过的恢复原样。
QString write(const Values& values)
{
    for (auto it = values.begin(); it != values.end(); ++it)
        if (!validName(it.key()) || !validValue(it.value()))
            return QCoreApplication::translate("ws::backupsecrets", "备份里的密码和密钥不完整");
    credentials::Session session;
    credentials::Support state = credentials::kReady;
    const auto prefix = credentials::base() + u"plugin/";
    std::vector<std::pair<QString, QByteArray>> before;
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto key = prefix + it.key();
        const auto old = session.read(key, state);
        if (state.state == credentials::State::Ready && session.write(key, it.value().toUtf8(), state)) {
            before.emplace_back(key, old.value_or(QByteArray()));
            continue;
        }
        credentials::Support undo;
        for (const auto& [name, value] : before) session.write(name, value, undo);
        if (undo.state != credentials::State::Ready && !before.empty()) qWarning("Cannot restore earlier passwords (%s)", undo.code);
        break;
    }
    credentials::forget();
    credentials::settle(state);
    if (state.state == credentials::State::Ready) credentials::note(credentials::Plugins, state);
    return credentials::problem();
}
std::optional<QString> password()
{
    const auto found = own();
    return found ? std::optional(found->password) : std::nullopt;
}
bool hasPassword() { return own().has_value(); }
QString setPassword(const QString& password)
{
    QByteArray blob;
    if (!password.isEmpty()) {
        if (password.size() < kShortest)
            return QCoreApplication::translate("ws::backupsecrets", "备份密码至少要 %1 个字符").arg(kShortest);
        QByteArray salt(kSaltBytes, Qt::Uninitialized);
        if (RAND_bytes(reinterpret_cast<unsigned char*>(salt.data()), salt.size()) != 1) return u"RAND_bytes"_s;
        blob = salt.toBase64() + ':' + password.toUtf8();
    }
    credentials::Support state;
    credentials::Session().write(passwordKey(), blob, state);
    wipe(blob);
    credentials::settle(state);
    if (state.state == credentials::State::Ready) credentials::note(credentials::OwnPassword, state);
    return credentials::problem();
}
QByteArray sealedNow()
{
    const auto found = own();
    if (!found) return {};
    const auto values = read();
    if (values.isEmpty()) return {};
    auto bytes = seal(values, found->password, found->salt);
    if (bytes.isEmpty()) credentials::settle({credentials::State::Failed, "rejected", {}});
    return bytes;
}
void useRoot(const QString& name)
{
    QMutexLocker lock(&credentials::mutex);
    credentials::root = name;
}
#include "backupSeal.inc"
}
