#pragma once
#include <QObject>
#include <QDBusConnection>
#include <QTimer>
#include <QVariantMap>
#include <functional>

struct ei;
struct ei_device;
class QSocketNotifier;

namespace ws {
class RemoteInput final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
public:
    enum class Capability { Keyboard, Pointer };
    RemoteInput(QObject* parent, QString path, Capability capability, std::function<QString(bool)> problemText);
    ~RemoteInput() override;
    bool available() const;
    bool busy() const;
    bool isLocked() const { return locked; }
    QString problem() const;
    Q_INVOKABLE void enable(bool on);
    static bool isTerminal(const QString& name);
    bool send(const QList<unsigned>& keys);
    QList<QList<unsigned>> strokes(const QString& text);
    bool move(int x,int y);
    bool click(int key,bool down,int ticks);
signals:
    void changed();
    void failure(const QString& stage,const QString& problem,bool retrying);
private slots:
    void lockChanged(bool on);
    void closed();
    void response(uint status,const QVariantMap& values);
private:
    void start(bool on);
    void reset(bool keepSession=false);
    void failed(const char* stage,bool transient=false);
    void ask(QString step,QVariantMap options);
    void connectEis();
    void dispatch();
    const QString tokenPath;
    const bool pointer;
    const std::function<QString(bool)> problemText;
    bool reconnect=false;
    bool locked=false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QTimer timeout;
    QString path, session, method, message;
    ei* sender = nullptr;
    ei_device* device = nullptr;
    ei_device* buttons=nullptr;
    ei_device* scroll=nullptr;
    unsigned pressed=0;
    QSocketNotifier* notifier = nullptr;
    uint32_t group=0,lockedMods=0;
    uint32_t sequence = 0;
    quint64 generation = 0;
    int retries = 0;
};
}
