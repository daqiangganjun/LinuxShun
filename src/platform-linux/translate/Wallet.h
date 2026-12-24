#pragma once
#include "winshun.h"
#include <QSettings>
#include <QFile>
#include <QDir>
#include <QDBusConnectionInterface>
#include <QCryptographicHash>
#include <KWallet>
namespace ws::captureplugin {
using namespace Qt::StringLiterals;
inline bool readKey(const QString& ini, const QString& field, winshun::Json::Object& values)
{
    using Wallet = KWallet::Wallet;
    auto* bus = QDBusConnection::sessionBus().interface();
    if (!bus || qEnvironmentVariableIsSet("WINSHUN_NESTED") || qEnvironmentVariableIsSet("WINSHUN_PREVIEW")
        || qEnvironmentVariable("QT_QPA_PLATFORM") == u"offscreen"
        || !bus->isServiceRegistered(u"org.kde.kwalletd6"_s).value()
        || !Wallet::isEnabled() || !Wallet::isOpen(Wallet::NetworkWallet()))
        return false;
    std::unique_ptr<Wallet> wallet(Wallet::openWallet(Wallet::NetworkWallet(), 0, Wallet::Synchronous));
    if (!wallet || !wallet->isOpen() || !wallet->setFolder(u"LinuxShun"_s))
        return false;
    const auto id = QString::fromLatin1(QCryptographicHash::hash(QDir::cleanPath(ini).toUtf8(), QCryptographicHash::Sha256).toHex());
    QMap<QString,QString> entries;
    if (!wallet->hasEntry(id) || wallet->readMap(id, entries) != 0)
        return false;
    for (const auto& key : {field, u"apiKey"_s}) {
        if (key == u"apiKey" && (field == u"zhipuKey" || field == u"siliconflowKey"))
            continue;
        auto secret = entries.value(u"winshun.translate/"_s + key);
        if (!secret.isEmpty()) {
            values[key.toStdString()] = secret.toStdString();
            return true;
        }
    }
    return false;
}

}
