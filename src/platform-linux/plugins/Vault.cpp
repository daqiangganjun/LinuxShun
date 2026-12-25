#include "Vault.h"
#include "common/SecretService.h"
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMetaType>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::vault {
namespace {
bool is(const Support& result, const char* code) { return !qstrcmp(result.code, code); }

const auto kKde = u"org.kde.secretservicecompat"_s;
const Support kLocked {desktop::State::NeedsConsent, "locked", u"密钥环已锁定，需要先解锁。"_s};
const Support kAbsent {desktop::State::Ready, "not-found", {}};
QString config(QStandardPaths::StandardLocation place, const QString& file) { return QStandardPaths::writableLocation(place) + u'/' + file; }

// 登录时没有打开钱包的话，KDE 的密钥服务要到有人启动它才在总线上。
bool stoppedInKde()
{
    auto* const bus = QDBusConnection::sessionBus().interface();
    return bus && !bus->isServiceRegistered(kKde).value() && bus->activatableServiceNames().value().contains(kKde);
}
// 服务没运行时，从它的条目属性文件（不含密码）判断有没有保存过。
bool keptInKde()
{
    QDirIterator files(config(QStandardPaths::GenericDataLocation, u"kwalletd"_s), {u"*_attributes.json"_s}, QDir::Files);
    while (files.hasNext()) {
        QFile file(files.next());
        if (!file.open(QIODevice::ReadOnly) || file.readAll().contains("\"linuxshun\"")) return true;
    }
    return false;
}
// ksecretd 锁着时也能列出条目，列不出就是没有保存过。
struct Kde {
    const QDBusConnection bus = QDBusConnection::sessionBus();
    const QString secrets = u"org.freedesktop.secrets"_s, root = u"/org/freedesktop/secrets"_s, service = u"org.freedesktop.Secret.Service"_s;
    const QString wallets = u"org.kde.ksecretd"_s;

    QVariantList ask(const QString& name, const QString& path, const QString& interface, const QString& method, const QVariantList& arguments) const
    {
        auto message = QDBusMessage::createMethodCall(name, path, interface, method);
        message.setArguments(arguments);
        message.setAutoStartService(false);
        return bus.call(message, QDBus::Block, 1000).arguments();
    }
    bool running() const
    {
        auto* const names = bus.interface();
        const auto owner = names ? names->serviceOwner(wallets).value() : QString();
        return !owner.isEmpty() && names->serviceOwner(secrets).value() == owner;
    }
};
// 钱包都已打开、又不会逐个程序确认时，请求解锁不会出现窗口。有一处拿不准就返回 false，留给用户点。
bool openInKde()
{
    const Kde kde;
    if (!kde.running()) return false;
    using Attributes = QMap<QString, QString>;
    qDBusRegisterMetaType<Attributes>();
    QStringList collections {kde.ask(kde.secrets, kde.root, kde.service, u"ReadAlias"_s, {u"default"_s}).value(0).value<QDBusObjectPath>().path()};
    const auto found = kde.ask(kde.secrets, kde.root, kde.service, u"SearchItems"_s, {QVariant::fromValue(Attributes {{u"application"_s, u"linuxshun"_s}})});
    for (const auto& item : qdbus_cast<QList<QDBusObjectPath>>(found.value(1))) collections << item.path().section(u'/', 0, 5);
    collections.removeDuplicates();
    const QSettings rules(config(QStandardPaths::GenericConfigLocation, u"kwalletrc"_s), QSettings::IniFormat);
    const bool everyTime = rules.value(u"Wallet/Prompt on Open"_s, false).toBool();
    for (const auto& collection : std::as_const(collections)) {
        const auto wallet = kde.ask(kde.secrets, collection, u"org.freedesktop.DBus.Properties"_s, u"Get"_s,
            {u"org.freedesktop.Secret.Collection"_s, u"Label"_s}).value(0).value<QDBusVariant>().variant().toString();
        if (wallet.isEmpty() || !kde.ask(kde.wallets, u"/ksecretd"_s, u"org.kde.KWallet"_s, u"isOpen"_s, {wallet}).value(0).toBool()) return false;
        if (everyTime && !rules.value(u"Auto Allow/"_s + wallet).toStringList().contains(kde.secrets)) return false;
    }
    return true;
}
QString located(const QString& path)
{
    const auto real = QFileInfo(path).canonicalFilePath();
    return real.isEmpty() ? QDir::cleanPath(path) : real;
}
}

QString prefix(const QString& ini)
{
    const auto usual = config(QStandardPaths::GenericConfigLocation, u"linuxshun/linuxshun.ini"_s);
    const auto path = located(ini);
    if (path == located(usual)) return {};
    return u"profile/"_s + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().first(16)) + u'/';
}

Vault::Vault()
{
    if (!qEnvironmentVariableIsSet("LINUXSHUN_PREVIEW") && qEnvironmentVariable("QT_QPA_PLATFORM") != u"offscreen")
        m_store = desktop::makeSecretService();
}
template<class F> auto Vault::attempt(F operation, Support& result)
{
    if (!m_store) {
        result = {desktop::State::Unsupported, "no-service", u"预览和离屏测试不使用密钥服务。"_s};
        return decltype(operation()) {};
    }
    auto value = operation();
    if (is(result, "locked") && openInKde()) {
        Support unlocked;
        if (m_store->unlock(unlocked)) value = operation();
    }
    return value;
}
std::optional<QByteArray> Vault::read(const QString& key, Support& result)
{
    auto value = attempt([&] { return m_store->read(key, result); }, result);
    if (!m_store) return value;
    if (is(result, "no-service") && stoppedInKde()) result = keptInKde() ? kLocked : kAbsent;
    else if (is(result, "locked") && Kde().running()) {
        Support listed;
        const auto kept = m_store->keys(key, listed);
        if (is(listed, "locked") && !kept.contains(key)) result = kAbsent;
    }
    return value;
}
bool Vault::write(const QString& key, const QByteArray& value, Support& result)
{
    const bool done = attempt([&] { return m_store->write(key, value, result); }, result);
    if (m_store && is(result, "no-service") && stoppedInKde()) result = kLocked;
    return done;
}
QStringList Vault::keys(const QString& prefix, Support& result)
{
    const auto found = attempt([&] { return m_store->keys(prefix, result); }, result);
    if (!m_store) return found;
    if (is(result, "no-service") && stoppedInKde()) result = keptInKde() ? kLocked : kAbsent;
    else if (found.isEmpty() && is(result, "locked") && Kde().running()) result = kAbsent;
    return found;
}
bool Vault::usable(Support& result)
{
    attempt([&] { return m_store->read(u"sync/key"_s, result); }, result);
    if (m_store && is(result, "no-service") && stoppedInKde()) result = kLocked;
    return result.state == desktop::State::Ready;
}
bool Vault::unlock(Support& result)
{
    if (m_store && stoppedInKde()) QDBusConnection::sessionBus().interface()->startService(kKde);
    return attempt([&] { return m_store->unlock(result); }, result);
}
}
