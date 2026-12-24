#pragma once
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <functional>

namespace ws::integration {
class Probe final : public QObject {
public:
    ~Probe() override;
    using Reply = std::function<void(QJsonObject)>;
    explicit Probe(QObject* parent);
    void request(QJsonObject args,Reply done);
    void cancel(bool stop);
private:
    void send();
    void finish(QJsonObject result);
    void closeWorker();
    QProcess* worker=nullptr;
    QTimer idle, timeout;
    QJsonObject next;
    Reply pending, current;
    bool editing=false, busy=false;
};
}
