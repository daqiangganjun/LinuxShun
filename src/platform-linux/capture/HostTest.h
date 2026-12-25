#pragma once
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTest>

namespace ws::captureplugin {
using namespace Qt::StringLiterals;
class TestHost {
public:
    QProcess process;
    QList<QJsonObject> timings;
    QList<QJsonObject> tools;
    int registrations = 0;
    int releases = 0;
    int translations = 0;
    QStringList requests;
    bool supersede=false;
    std::function<QString(const QString&)> translator;
    int hidden = 0;
    bool ready = false;
    QByteArray diagnostic;

    bool start(const QString& root)
    {
        if (!QDir().mkpath(root))
            return false;
        QFile file(root + u"/capture.ini"_s);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        file.write("[Capture]\nHotkey=Ctrl+Alt+A\nPinKeep=false\nHistoryCount=0\n");
        file.close();
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QCoreApplication::applicationDirPath() + u"/LinuxShunCapture"_s, {u"--plugin"_s});
        if (!process.waitForStarted())
            return false;
        send({{u"id"_s, 1}, {u"method"_s, u"initialize"_s}, {u"params"_s, QJsonObject{
            {u"dataDir"_s, root}, {u"capabilities"_s, QJsonObject{{u"hostHotkeys"_s, true}}}}}});
        return wait([this] { return ready && registrations > 0; });
    }

    void send(QJsonObject obj)
    {
        obj.insert(u"jsonrpc"_s, u"2.0"_s);
        process.write(QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n');
    }
    void trigger()
    {
        send({{u"method"_s, u"hotkey"_s}, {u"params"_s, QJsonObject{{u"key"_s, u"Ctrl+Alt+A"_s}}}});
    }
    void drain()
    {
        while (process.canReadLine()) {
            const auto line = process.readLine().trimmed();
            if (line.startsWith("Capture latency ")) {
                timings.append(QJsonDocument::fromJson(line.mid(line.indexOf('{'))).object());
                continue;
            }
            if (line.contains("Capture overlay withdrawn"))
                ++hidden;
            if (!line.startsWith('{'))
                diagnostic += line + '\n';
            const auto message = QJsonDocument::fromJson(line).object();
            if (message.value(u"id"_s).toInt() == 1)
                ready = message.value(u"result"_s).toObject().value(u"name"_s).toString() == u"linuxshun.capture";
            if (message.value(u"method"_s).toString() != u"winshun/tool")
                continue;
            const auto params = message.value(u"params"_s).toObject();
            const auto args = params.value(u"arguments"_s).toObject();
            QJsonObject result;
            if (params.value(u"name"_s).toString() == u"register_hotkeys") {
                const auto keys = args.value(u"keys"_s).toArray();
                if (keys.contains(u"Ctrl+Alt+A"_s))
                    ++registrations;
                if (keys.isEmpty())
                    ++releases;
                result = {{u"errors"_s, QJsonObject{}}, {u"reasons"_s, QJsonObject{}}};
            } else if (params.value(u"name"_s).toString() == u"translate_text") {
                requests.append(args.value(u"requestId"_s).toString());
                if (args.value(u"text"_s).toString().contains(u"2026"))
                    ++translations;
                const auto answer=translator ? translator(args.value(u"text"_s).toString()) : QString{};
                result = {{u"state"_s, answer.isEmpty() ? u"failed"_s : u"ok"_s}, {u"text"_s, answer}};
            } else if (params.value(u"name"_s).toString() == u"clipboard_add_image") {
                tools.append(args);
                if (supersede) {
                    send({{u"id"_s,message.value(u"id"_s)},{u"error"_s,QJsonObject{{u"message"_s,u"Superseded"_s}}}});
                    continue;
                }
            }
            if (process.state() == QProcess::Running)
                send({{u"id"_s, message.value(u"id"_s)}, {u"result"_s, result}});
        }
    }
    template<class Check>
    bool wait(Check check, int limit = 4000)
    {
        QDeadlineTimer deadline(limit);
        do {
            drain();
            if (check())
                return true;
            QTest::qWait(5);
        } while (!deadline.hasExpired());
        qWarning().noquote() << "Host timeout after" << timings.size() << "frames and" << hidden << "withdrawals:" << diagnostic.right(1024);
        return false;
    }
    ~TestHost()
    {
        if (process.state() == QProcess::Running) {
            process.closeWriteChannel();
            process.waitForFinished(3000);
        }
    }
};
}
