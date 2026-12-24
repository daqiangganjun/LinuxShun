#pragma once
#include "Proxy.h"
#include <windows.h>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QTimer>
#include <thread>
#include <strings.h>
inline constexpr DWORD ERROR_INVALID_PARAMETER=87, ERROR_FILE_TOO_LARGE=223, ERROR_WINHTTP_TIMEOUT=12002,
    ERROR_WINHTTP_INVALID_URL=12005, ERROR_WINHTTP_UNRECOGNIZED_SCHEME=12006, ERROR_WINHTTP_NAME_NOT_RESOLVED=12007,
    ERROR_WINHTTP_CANNOT_CONNECT=12029, ERROR_WINHTTP_CONNECTION_ERROR=12030, ERROR_WINHTTP_SECURE_FAILURE=12175;
inline int _strnicmp(const char* a,const char* b,size_t n) { return strncasecmp(a,b,n); }
inline bool loopbackUrl(const QUrl& url) { return QHostAddress(url.host()).isLoopback() || url.host()==u"localhost"; }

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
