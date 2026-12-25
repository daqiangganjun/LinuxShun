#include "Updater.h"
#include "Settings.h"
#include "Version.h"
#include "platform/Http.h"
#include "platform/IniStore.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonObject>
#include <QJsonDocument>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QNetworkProxy>

using namespace Qt::StringLiterals;
using namespace ws;
namespace ws { QNetworkProxy updateProxy(); }
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral(WINSHUN_VERSION ".1"));
    QTemporaryDir profile;
    if (!profile.isValid()) return 1;
    Settings::useProfile(profile.path());
#ifdef LINUXSHUN_UPDATE_TEST
    if (app.arguments().contains(u"--package"_s)) {
        Updater updater;
        QEventLoop loop;
        QObject::connect(&updater, &Updater::changed, &loop, [&] {
            if (!updater.checking()) loop.quit();
        });
        QTimer::singleShot(4000, &loop, &QEventLoop::quit);
        updater.check(true);
        if (updater.checking()) loop.exec();
        if (!updater.available() || !updater.problem().isEmpty()) return 5;
        if (!updater.packageInstall()) { qInfo("Manual release only"); return 0; }
        QObject::connect(&updater, &Updater::installChanged, &loop, [&] {
            if (updater.installStage().isEmpty()) loop.quit();
        });
        updater.install();
        if (app.arguments().contains(u"--cancel"_s)) updater.cancelInstall();
        if (!updater.installStage().isEmpty()) loop.exec();
        if (!updater.installStage().isEmpty()) return 6;
        if (!updater.installProblem().isEmpty()) {
            qInfo("Installer failure reported");
            return 7;
        }
        return 0;
    }
#endif
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return 2;
    qputenv("LINUXSHUN_UPDATE_FEED", "http://127.0.0.1:" + QByteArray::number(server.serverPort()) + "/latest");
    int calls = 0, found = 0;
    QByteArray response, request;
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n")) return;
            request = socket->readAll();
            ++calls;
            socket->write(response);
            socket->disconnectFromHost();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    });
    auto check = [&](Updater& updater, int code, QByteArray tag, bool manual = true) {
        QByteArray body = tag.startsWith('v')
            ? QJsonDocument(QJsonObject{{u"tag_name"_s, QString::fromUtf8(tag)}, {u"body"_s, u"Release notes ![bad](https://invalid.invalid/icon.png) <img src=bad> <video src=bad>"_s},
                                        {u"html_url"_s, u"https://invalid.invalid"_s}}).toJson()
            : tag;
        response = "HTTP/1.1 " + QByteArray::number(code) + " Response\r\nETag: \"a\"\r\nRetry-After: 180\r\n"
            "Connection: close\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size())
            + "\r\n\r\n" + body;
        auto before = calls;
        QEventLoop loop;
        auto connection = QObject::connect(&updater, &Updater::changed, &loop, [&] { if (!updater.checking()) loop.quit(); });
        QTimer::singleShot(1800, &loop, &QEventLoop::quit);
        updater.check(manual);
        if (updater.checking()) loop.exec();
        QObject::disconnect(connection);
        qInfo() << "Fake feed" << code << tag << calls;
        return !updater.checking() && calls == before + 1 && request.startsWith("GET /latest HTTP/")
            && request.contains("User-Agent: LinuxShun\r\n") && !request.contains("Cookie:")
            && !request.contains("Authorization:") && !request.contains(WINSHUN_VERSION);
    };
#define CHECK(test) do { if (!(test)) { qCritical() << "Update test failed" << __LINE__ << #test; return 1; } } while (false)
    http::setProxy(http::Proxy::Named, u"127.0.0.1:8021"_s);
    CHECK(updateProxy().type()==QNetworkProxy::HttpProxy && updateProxy().port()==8021 && updateProxy().hostName()==u"127.0.0.1");
    http::setProxy(http::Proxy::None);
    CHECK(updateProxy().type()==QNetworkProxy::NoProxy);
    http::setProxy(http::Proxy::System);
    CHECK(updateProxy().type()==QNetworkProxy::DefaultProxy);
    Updater updater;
    QObject::connect(&updater, &Updater::found, [&] { ++found; });
    updater.setReporting(true);
    updater.fetchUserCounts();
    CHECK(updater.currentVersion() == QStringLiteral(WINSHUN_VERSION ".1"));
    CHECK(check(updater, 404, "{}") && updater.noReleases() && updater.problem().isEmpty() && found == 0);
    CHECK(check(updater, 200, "v" WINSHUN_VERSION ".1") && !updater.available() && !updater.noReleases() && updater.problem().isEmpty());
    CHECK(check(updater, 200, "v" WINSHUN_VERSION ".2") && updater.available() && updater.badge() && found == 1);
    CHECK(request.contains("If-None-Match: \"a\""));
    CHECK(!updater.summary().contains(u"invalid.invalid") && !updater.summary().contains(u"<img"));
    updater.skip();
    CHECK(updater.skipped() && !updater.badge());
    CHECK(check(updater, 304, {}, false) && updater.skipped() && found == 1);
    const auto upstream = QString::number(WINSHUN_VERSION_MAJOR) + u'.' + QString::number(WINSHUN_VERSION_MINOR)
        + u'.' + QString::number(WINSHUN_VERSION_PATCH+1);
    CHECK(check(updater, 200, "v" + upstream.toLatin1()) && updater.availableVersion() == upstream && found == 2);
    CHECK(check(updater, 200, "broken") && !updater.problem().isEmpty());
    CHECK(check(updater, 200, "v0.99.invalid") && !updater.problem().isEmpty());
    CHECK(check(updater, 403, {}, false) && updater.problem().isEmpty() && found == 2);
    CHECK(!check(updater, 200, "v0.99.18") && updater.problem().contains(u"GitHub"));
    ini::Store::of(Settings::dataDir() + u"/update.ini"_s).setValue(u"RetryAfter"_s, QDateTime());
    Updater next;
    CHECK(check(next, 429, {}) && next.problem().contains(u"GitHub"));
    CHECK(!check(next, 200, "v0.99.18") && !next.available());
    return 0;
}
