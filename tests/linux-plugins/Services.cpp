#include "GoPaths.h"
#include "PluginSettings.h"
#include "QtHttp.h"
#include "WebShortcut.h"
#include "ZeroCode.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

using namespace Qt::StringLiterals;
namespace ws::plugin {
#include "zeroCommands.inc"
QString expanded(const QString& path) { return plugins::expandPath(path); }
#include "zeroAnswers.inc"
}

using namespace ws;
class Services : public QObject {
    Q_OBJECT
private slots:
    void installedManifests()
    {
        for (const auto& name : {"go","web","bookmarks","devtools","switches","archive","kill","tools","expander","topmost","break"}) {
            QString error;
            auto value = plugin::Manifest::load(QStringLiteral(PLUGIN_DIR)+u"/linuxshun."_s+QString::fromLatin1(name)+u"/plugin.json",&error);
            QVERIFY2(value,qPrintable(QString::fromLatin1(name)+u' '+error));
            if (value->webSearch) {
                auto urls = defaultWebShortcuts();
                auto selected = typedKeyword(urls,u"gh C++");
                QVERIFY(selected);
                QVERIFY(urls.at(selected->index).searchUrl(selected->words).contains(u"C%2B%2B"));
            } else if (!value->runtime) {
                auto run = [&](QStringView command,QString words = {}) {
                    return plugin::runZeroCode(*value->command(command),words,u"zh"_s);
                };
                QCOMPARE(run(u"dl").front().open.target,QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
                QCOMPARE(run(u"go",u"hosts"_s).front().open.target,u"/etc/hosts"_s);
                QCOMPARE(run(u"np",u"/a b"_s).front().open.target,u"kate"_s);
                QCOMPARE(run(u"pdf",u"file"_s).front().searchQuery,u"ext:pdf file"_s);
            }
        }
    }
    void settings()
    {
        using J = winshun::Json;
        const auto data = J::parse(R"({"settings":[{"key":"count","default":7},{"key":"name"},{"type":"password","key":"key","default":"none"}]})");
        auto settings = plugins::pluginSettings(J::Object{{"name","test"},{"unknown",1}},*data);
        QCOMPARE(settings["count"].toInt(),7);
        QVERIFY(!settings.has("unknown") && !settings.has("key"));
        QCOMPARE(settings["name"].toString(),std::string("test"));
    }
    void http()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server,&QTcpServer::newConnection,this,[&] {
            auto* channel = server.nextPendingConnection();
            connect(channel,&QTcpSocket::readyRead,channel,[channel] {
                channel->readAll();
                channel->write("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc");
                channel->disconnectFromHost();
            });
        });
        std::atomic_bool cancel{false};
        const QNetworkRequest request(QUrl(u"http://127.0.0.1:%1"_s.arg(server.serverPort())));
        auto reply = plugins::http(request,"GET",{},cancel,2000);
        QCOMPARE(reply.status,200);
        QCOMPARE(reply.body,QByteArray("abc"));
        QVERIFY(!plugins::http(request,"GET",{},cancel,2000,1).error.isEmpty());
        cancel = true;
        QCOMPARE(plugins::http(request,"GET",{},cancel).error,u"Canceled"_s);
    }
};
QTEST_GUILESS_MAIN(Services)
#include "Services.moc"
