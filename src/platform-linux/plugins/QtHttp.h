#pragma once
#include <QNetworkRequest>
#include <atomic>
namespace ws::plugins {
struct HttpResult {
    int status = 0;
    QByteArray body;
    QString error;
};
HttpResult http(QNetworkRequest request, QByteArray method, const QByteArray& data,
                const std::atomic_bool& cancel, int timeoutMs = 15000, qsizetype limit = 8 << 20);
}
