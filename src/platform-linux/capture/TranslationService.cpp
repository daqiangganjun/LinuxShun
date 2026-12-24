#include <QRegularExpression>
#include "TranslationService.h"
#include "Translate.h"
#include "Wallet.h"
#include "LocalModels.h"

#include <QSettings>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDBusConnectionInterface>
#include <KWallet>
#include <QCryptographicHash>
#include <QHostAddress>

namespace ws::captureplugin {
using namespace Qt::StringLiterals;

QJsonObject translateWords(const QString& ini, const QString& input, const Cancel& cancel)
{
    QSettings file(ini, QSettings::IniFormat);
    file.beginGroup(u"Plugin.winshun.translate"_s);
    winshun::Json::Object fields;
    QFile manifest(u":/translate/plugin.json"_s);
    if (!manifest.open(QIODevice::ReadOnly))
        return {{u"state"_s, u"failed"_s}, {u"message"_s, QObject::tr("无法读取翻译插件清单。")}};
    QStringList providers, passwordFields;
    const auto settings = QJsonDocument::fromJson(manifest.readAll()).object().value(u"settings"_s).toArray();
    for (const auto& setting : settings) {
        const auto entry = setting.toObject();
        const auto key = entry.value(u"key"_s).toString();
        if (entry.value(u"type"_s).toString() == u"password") {
            passwordFields.append(key);
            continue;
        }
        if (key == u"provider")
            for (const auto& option : entry.value(u"options"_s).toArray())
                providers.append(option.toObject().value(u"value"_s).toString());
        if (file.contains(u"Setting."_s + key))
            fields[key.toStdString()] = file.value(u"Setting."_s + key).toString().toStdString();
    }
    auto service = ::tr::settingsFrom(fields);
    if (!providers.contains(QString::fromStdString(service.provider)) || service.provider == "none")
        return {{u"state"_s, u"service"_s}};
    if (!file.value(u"Enabled"_s, true).toBool())
        return {{u"state"_s, u"plugin"_s}, {u"off"_s, true}};
    if (::tr::awaitingKey(service)) {
        const auto field = QString::fromStdString(::tr::keyField(service.provider));
        if (cancel->load()) return {};
        if (passwordFields.contains(field) && readKey(ini, field, fields))
            service = ::tr::settingsFrom(fields);
        else if (!wsplugin::probeLocalModels(service.localModels,1500).chat.empty())
            service = ::tr::standIn(service);
        else
            return {{u"state"_s, u"service"_s}, {u"message"_s, QObject::tr("请在系统设置中启用并解锁 KDE 钱包，在翻译设置中重新保存密钥，或下载本地模型")}};
    }
    const auto text = input.toStdString();
    const auto call = ::tr::buildRequest(service, text, ::tr::targetOf(text, service.target));
    const QUrl url(QString::fromStdString(call.url));
    const auto host = url.host().toLower().remove(QRegularExpression(u"[.]+$"_s));
    const bool local = QHostAddress(host).isLoopback() || host == u"localhost";
    if (service.provider == "local" && (!local || !QHostAddress(host).isLoopback()))
        return {{u"state"_s, u"service"_s}, {u"message"_s, QObject::tr("本地模型只允许使用回环地址")}};
    if (!url.isValid() || !url.userInfo().isEmpty() || (url.scheme() != u"https" && !(url.scheme() == u"http" && local))
        || host == u"lcstp.com" || host.endsWith(u".lcstp.com") || host == u"cnb.cool" || host.endsWith(u".cnb.cool"))
        return {{u"state"_s, u"service"_s}, {u"message"_s, QObject::tr("请检查翻译服务地址。")}};
    QNetworkAccessManager manager;
    manager.setProxy(ws::network::proxy(url,ini));
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(local ? 180000 : 20000);
    request.setRawHeader("Content-Type", "application/json");
    if (call.authorization.find_first_of("\r\n") != std::string::npos)
        return {{u"state"_s, u"service"_s}};
    if (!call.authorization.empty())
        request.setRawHeader("Authorization", QByteArray::fromStdString(call.authorization));
    for (const auto& [key, value] : call.headers) {
        if (value.find_first_of("\r\n") != std::string::npos)
            return {{u"state"_s, u"service"_s}};
        request.setRawHeader(QByteArray::fromStdString(key), QByteArray::fromStdString(value));
    }
    for (const auto& body : {call.body, call.plainBody}) {
        if (cancel->load() || body.empty())
            break;
        QEventLoop wait;
        auto* reply = manager.post(request, QByteArray::fromStdString(body));
        QTimer stop;
        QObject::connect(&stop, &QTimer::timeout, &wait, [cancel, reply] { if (cancel->load()) reply->abort(); });
        stop.start(10);
        QObject::connect(reply, &QIODevice::readyRead, &wait, [reply] {
            if (reply->bytesAvailable() > 2 * 1024 * 1024)
                reply->abort();
        });
        QObject::connect(reply, &QNetworkReply::finished, &wait, &QEventLoop::quit);
        if (!reply->isFinished())
            wait.exec();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (::tr::refusedRequest(status) && !call.plainBody.empty() && body != call.plainBody)
            continue;
        if (reply->error() || status != 200)
            return {{u"state"_s, u"failed"_s}, {u"message"_s, QObject::tr("请检查翻译服务设置和网络连接（HTTP %1）。").arg(status)}};
        auto answer = ::tr::parseAnswer(service, reply->readAll().toStdString(), true, ::tr::linesOf(text).size());
        return {{u"state"_s, answer.ok ? u"ok"_s : u"failed"_s}, {u"text"_s, QString::fromStdString(answer.text)},
                {u"message"_s, QString::fromStdString(answer.error)}};
    }
    return {{u"state"_s, u"failed"_s}};
}
}
