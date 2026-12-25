#pragma once
#include "Translate.h"
#include "Wallet.h"
#include "Proxy.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <csignal>
#include <QProcess>

// 宿主只在 initialize/settingsChanged 经凭据库传入密码字段，不能从 INI 回填。
inline winshun::Json pluginSettings(const winshun::Json& input,const std::string& data)
{
    using namespace Qt::StringLiterals;
    ws::network::settingsPath(QString::fromStdString(data));
    winshun::Json::Object result;
    QFile file(u":/translate/plugin.json"_s);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Translation manifest unavailable");
    auto manifest=QJsonDocument::fromJson(file.readAll()).object();
    QStringList passwords;
    for (const auto& row:manifest.value(u"settings"_s).toArray()) {
        const auto item=row.toObject();
        const auto name=item.value(u"key"_s).toString();
        if (name.isEmpty()) continue;
        auto key=name.toStdString();
        if (item.value(u"type"_s).toString()==u"password") passwords.append(name);
        if (input.has(key.c_str())) result[key]=input[key.c_str()];
    }
#ifdef TRANSLATION_FIXTURE
    const auto local=input["localEndpoint"].toString();
    if (local.starts_with("http://127.0.0.1:")) result["localEndpoint"]=local;
#else
    const auto selected=tr::settingsFrom(result);
    if (tr::awaitingKey(selected)) {
        const auto key=QString::fromStdString(tr::keyField(selected.provider));
        const auto ini=ws::network::settingsPath();
        if (passwords.contains(key) && !ws::captureplugin::readKey(ini,key,result))
            qWarning("No translation key. Save one in settings, or unlock the system password service if one was saved.");
    }
#endif
    return result;
}
