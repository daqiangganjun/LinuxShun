#include "QtHttp.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QHostAddress>
#include <QEventLoop>
#include <QTimer>

namespace ws::plugins {
HttpResult http(QNetworkRequest request, QByteArray method, const QByteArray& data,
                const std::atomic_bool& cancel, int timeoutMs, qsizetype limit)
{
    const auto url = request.url();
    if (!ws::network::allowed(url) || (url.scheme() != u"https" && !(url.scheme() == u"http" &&
        (QHostAddress(url.host()).isLoopback() || url.host() == u"localhost"))))
        return {0, {}, QStringLiteral("Expected HTTPS or loopback HTTP")};
    if (cancel) return {0, {}, QStringLiteral("Canceled")};
    QNetworkAccessManager manager;
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto* reply = manager.sendCustomRequest(request, method, data);
    HttpResult result;
    QEventLoop loop;
    QTimer deadline, poll;
    auto stop = [&](QString message) { result.error = message; reply->abort(); };
    QObject::connect(&deadline, &QTimer::timeout, [&] { stop(QStringLiteral("Timed out")); });
    QObject::connect(&poll, &QTimer::timeout, [&] { if (cancel) stop(QStringLiteral("Canceled")); });
    QObject::connect(reply, &QNetworkReply::readyRead, [&] {
        if (reply->bytesAvailable() > limit - result.body.size()) stop(QStringLiteral("Response too large"));
        else result.body += reply->readAll();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    deadline.start(std::max(1, timeoutMs));
    poll.start(50);
    if (!reply->isFinished()) loop.exec();
    result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() && result.error.isEmpty()) result.error = reply->errorString();
    return result;
}
}
