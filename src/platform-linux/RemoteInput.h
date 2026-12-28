#pragma once
#include "desktop/InputInjector.h"
#include <QDBusConnection>
#include <QTimer>
#include <QVariantMap>
#include <functional>

struct ei;
struct ei_device;
class QSocketNotifier;

namespace ws {
namespace portal { class RemoteDesktop; }
class RemoteInput final : public desktop::InputInjector {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
public:
    enum class Capability : unsigned { Keyboard=1, Pointer=2, Both=3 };
    RemoteInput(QObject* parent, QString path, Capability capability, std::function<QString(bool)> problemText);
    ~RemoteInput() override;
    const char* name() const override { return "portal"; }
    desktop::Support support() const override;
    bool available() const; // 要求的设备都已就绪
    bool busy() const override;
    bool isLocked() const { return locked; }
    QString problem() const;
    Q_INVOKABLE void enable(bool on) override;
    static bool isTerminal(const QString& name);
    bool send(const QList<unsigned>& keys) override;
    QList<QList<unsigned>> strokes(const QString& text) override;
    bool move(int x,int y) override;
    bool click(int key,bool down,int ticks) override;
    bool scrollSideways(int ticks) override;
signals:
    void changed();
    void granted(bool saved); // 门户刚给了授权
    void failure(const QString& stage,const QString& problem,bool retrying);
private:
    void lockChanged(bool on);
    void start(bool on);
    void reset(bool keepSession=false);
    void failed(const char* stage,bool transient=false);
    void connectEis();
    void dispatch();
    const QString tokenPath;
    const bool keys,pointer;
    const Capability capability;
    const std::function<QString(bool)> problemText;
    bool reconnect=false;
    bool locked=false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    QTimer timeout;
    QString message;
    portal::RemoteDesktop* grant=nullptr;
    ei* sender = nullptr;
    ei_device* device = nullptr; // 键盘
    ei_device* motion = nullptr;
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
