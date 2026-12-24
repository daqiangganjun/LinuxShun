#include "PluginSettings.h"
#include <QCryptographicHash>
#include <QDBusConnectionInterface>
#include <QDir>
#include <KWallet>

using namespace Qt::StringLiterals;
namespace ws::plugins {
winshun::Json pluginSettings(const winshun::Json& input, const winshun::Json& manifest)
{
    winshun::Json::Object result;
    for (const auto& setting : manifest["settings"].toArray()) {
        const auto key = setting["key"].toString();
        if (key.empty()) continue;
        if (input.has(key.c_str())) result[key] = input[key.c_str()];
        else if (setting.has("default") && setting["type"].toString() != "password")
            result[key] = setting["default"];
    }
    return result;
}

// 仅在需要指定字段时读取宿主同一配置的钱包，绝不从 ini 补回密码。
bool readKey(const QString& ini, const QString& plugin, const QString& field, winshun::Json::Object& values)
{
    using Wallet = KWallet::Wallet;
    if (ini.isEmpty() || field.isEmpty() || plugin.contains(u'/') || field.contains(u'/')
        || qEnvironmentVariableIsSet("WINSHUN_NESTED") || qEnvironmentVariableIsSet("WINSHUN_PREVIEW")
        || qEnvironmentVariable("QT_QPA_PLATFORM") == u"offscreen") return false;
    auto* bus = QDBusConnection::sessionBus().interface();
    if (!bus || !bus->isServiceRegistered(u"org.kde.kwalletd6"_s).value()
        || !Wallet::isEnabled() || !Wallet::isOpen(Wallet::NetworkWallet())) return false;
    std::unique_ptr<Wallet> wallet(Wallet::openWallet(Wallet::NetworkWallet(), 0, Wallet::Synchronous));
    if (!wallet || !wallet->isOpen() || !wallet->setFolder(u"LinuxShun"_s)) return false;
    const auto id = QString::fromLatin1(QCryptographicHash::hash(QDir::cleanPath(ini).toUtf8(), QCryptographicHash::Sha256).toHex());
    QMap<QString, QString> entries;
    if (!wallet->hasEntry(id) || wallet->readMap(id, entries) != 0) return false;
    const auto secret = entries.value(plugin + u'/' + field);
    if (secret.isEmpty()) return false;
    values[field.toStdString()] = secret.toStdString();
    return true;
}
}
