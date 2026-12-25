#include "Session.h"
#include "PackageConfig.h"
#include "../integration/Accessibility.h"
#include "../integration/ServiceMenus.h"
#include "Settings.h"
#include "IndexService.h"
#include "platform/IniStore.h"
#include <QPointer>
#include <QDeadlineTimer>

#include <QCoreApplication>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTimer>
#include <sys/socket.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace ws::package {
bool installed()
{
    static const bool managed = [] {
        if (QCoreApplication::applicationFilePath() != u"/usr/bin/linuxshun") return false;
        QFile list(u"/var/lib/dpkg/info/linuxshun.list"_s);
        return list.open(QIODevice::ReadOnly) && list.readAll().split('\n').contains("/usr/bin/linuxshun");
    }();
    return managed;
}

namespace {
using namespace std::chrono_literals;
void answer(QLocalSocket* socket, const char* status)
{
    socket->write(status);
    socket->flush();
    socket->disconnectFromServer();
}
}

void listen(QObject* app, Settings* settings, IndexService* index, std::function<bool()> release)
{
    if (!installed()) return;
    auto* server = new QLocalServer(app);
    server->setSocketOptions(QLocalServer::AbstractNamespaceOption);
    if (!server->listen(u"linuxshun.package.%1"_s.arg(getpid()))) {
        qWarning("Cannot open package control socket");
        return;
    }
    QObject::connect(server, &QLocalServer::newConnection, server, [=] {
        while (auto* socket = server->nextPendingConnection()) {
            ucred peer {};
            socklen_t len = sizeof(peer);
            if (getsockopt(socket->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != 0) {
                socket->deleteLater();
                continue;
            }
            socket->setReadBufferSize(32);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(60s, socket, &QObject::deleteLater);
            QObject::connect(socket, &QLocalSocket::readyRead, socket, [=] {
                if (!socket->canReadLine() || socket->property("saving").toBool()) return;
                const auto command = socket->readLine();
                if (command != "upgrade\n" && command != "remove\n") return answer(socket, "REQUEST");
                socket->setProperty("saving", true);
                const QDeadlineTimer deadline(55s);
                // 索引线程检查存盘；请求已断开或超时时，不能再退出用户实例。
                QPointer<QLocalSocket> client(socket);
                if (settings->unread) return answer(socket, "SETTINGS");
                settings->save();
                QMetaObject::invokeMethod(index, [=] {
                    const char* error = nullptr;
                    if (!ini::flush(4s)) error = "SETTINGS";
                    else if (index->isRefreshing()) error = "BUSY";
                    else if (!index->saveSnapshot() || index->storageFailed()) error = "INDEX";
                    QMetaObject::invokeMethod(qApp, [=] {
                        if (!client || client->state() != QLocalSocket::ConnectedState || deadline.hasExpired()) return;
                        if (error) return answer(client, error);
                        if (!ini::flush(0ms)) return answer(client, "SETTINGS");
                        if (command=="remove\n" && !integration::accessibility().release())
                            return answer(client,"ACCESSIBILITY");
                        if (!release()) return answer(client, "SHORTCUT");
                        QStringList args{u"wait"_s, QString::number(getpid())};
                        if (!Settings::profile().isEmpty()) args << u"--profile"_s << Settings::profile();
                        if (!QProcess::startDetached(u"/usr/lib/linuxshun/package-session"_s, args))
                            return answer(client, "RESTART");
                        if (command=="remove\n" && !integration::updatePluginMenus(nullptr))
                            qWarning("Unable to clean up plugin menus");
                        answer(client, "OK");
                        QCoreApplication::quit();
                    });
                }, Qt::QueuedConnection);
            });
        }
    });
}
}

static void packageVersion()
{
    QCoreApplication::setApplicationVersion(QStringLiteral(LINUXSHUN_VERSION));
}
Q_COREAPP_STARTUP_FUNCTION(packageVersion)
