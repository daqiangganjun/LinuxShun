#pragma once
#include <QHostAddress>
#include <QNetworkInterface>
#include <QNetworkProxyFactory>
#include <QSettings>
#include <QDir>
#include <QStandardPaths>
#include <QUrl>
#include <QMutex>
#include <QRegularExpression>

namespace ws::network {
using namespace Qt::StringLiterals;
inline QMutex profileLock;
inline QString profile;
inline QString settingsPath(const QString& data={})
{
    const QMutexLocker guard(&profileLock);
    if (!data.isEmpty()) {
        const QDir folder(data);
        const auto path=folder.absoluteFilePath(folder.dirName().endsWith(u".data") ?
            u"../../linuxshun/linuxshun.ini"_s : u"linuxshun.ini"_s);
        if (QFileInfo::exists(path)) profile=QDir::cleanPath(path);
    }
    if (!profile.isEmpty()) return profile;
    return QSettings(QSettings::IniFormat,QSettings::UserScope,u"linuxshun"_s,u"linuxshun"_s).fileName();
}
inline bool local(const QUrl& url)
{
    const auto host=url.host().toLower();
    const QHostAddress ip(host);
    return host==u"localhost" || host==u"localhost." || host.endsWith(u".localhost")
        || ip.isLoopback() || (!ip.isNull() && QNetworkInterface::allAddresses().contains(ip));
}
inline bool allowed(const QUrl& url)
{
    auto h=url.host().toLower();
    while (h.endsWith(u'.')) h.chop(1);
    return url.isValid() && !h.isEmpty() && url.userInfo().isEmpty() &&
        h!=u"lcstp.com" && !h.endsWith(u".lcstp.com") && h!=u"cnb.cool" && !h.endsWith(u".cnb.cool")
        && (url.scheme()==u"https" || url.scheme()==u"http");
}
inline QNetworkProxy parse(QString value,bool socks=false)
{
    value=value.trimmed();
    value.replace(QRegularExpression(u"\\s+(\\d+)$"_s),u":\\1"_s);
    if (!value.contains(u"://")) value.prepend(socks ? u"socks5://"_s : u"http://"_s);
    QUrl u(value);
    if (u.host().isEmpty()) return QNetworkProxy::NoProxy;
    socks=socks || u.scheme()==u"socks" || u.scheme()==u"socks5" || u.scheme()==u"socks5h";
    return QNetworkProxy(socks ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy,
        u.host(),u.port(socks?1080:8080),u.userName(),u.password());
}
inline QNetworkProxy proxy(const QUrl& url,const QString& path={})
{
    if (local(url)) return QNetworkProxy::NoProxy;
    QSettings ini(path.isEmpty()?settingsPath():path,QSettings::IniFormat);
    const auto mode=ini.value(u"Proxy/Mode"_s).toString().toLower();
    if (mode==u"none") return QNetworkProxy::NoProxy;
    if (mode==u"manual") return parse(ini.value(u"Proxy/Address"_s).toString());
    QSettings kde(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)+u"/kioslaverc"_s,QSettings::IniFormat);
    kde.beginGroup(u"Proxy Settings"_s);
    const int type=kde.value(u"ProxyType"_s,-1).toInt();
    if (type==0) return QNetworkProxy::NoProxy;
    if (type==1) {
        const auto excluded=kde.value(u"NoProxyFor"_s).toStringList().join(u',').split(u',',Qt::SkipEmptyParts);
        for (auto rule:excluded) {
            rule=rule.trimmed().toLower();
            if (rule.startsWith(u'.')) rule.remove(0,1);
            if (url.host()==rule || url.host().endsWith(u'.'+rule)) return QNetworkProxy::NoProxy;
        }
        for (auto key:{url.scheme()+u"Proxy"_s,u"httpProxy"_s,u"socksProxy"_s}) {
            auto value=kde.value(key).toString().trimmed();
            if (!value.isEmpty()) return parse(value,key==u"socksProxy");
        }
    }
    for (auto key:{url.scheme().toLatin1()+"_proxy",QByteArray("all_proxy"),QByteArray("http_proxy")}) {
        auto value=qEnvironmentVariable(key.constData(),qEnvironmentVariable(key.toUpper().constData()));
        if (!value.isEmpty()) return parse(value);
    }
    return QNetworkProxyFactory::systemProxyForQuery(QNetworkProxyQuery(url)).value(0,QNetworkProxy::NoProxy);
}
}
