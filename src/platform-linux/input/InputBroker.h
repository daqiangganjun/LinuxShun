#pragma once
// 主程序唯一的模拟键鼠会话。自动粘贴直接调用；官方插件经插件管道请求，见 AppInput.cpp。
// 只有进程内调用和这条管道两个入口，不开总线接口、套接字，也不进 MCP 与命令行。
#include "desktop/InputInjector.h"
#include "desktop/Session.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include <functional>
#include <map>

namespace ws::input {

struct Access {
    bool keyboard = false, pointer = false;
};

// 使用者能用哪些设备。kinds 是它会用到的，access 是用户现在允许的。
struct Policy {
    Access kinds;
    std::function<Access()> access;
    std::function<void(bool)> allow;
    std::function<void()> consent; // 使用者的用户操作要求授权时
    bool official = false;
};

class InputBroker : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)     // off asking connected lost locked unsupported
    Q_PROPERTY(QString reason READ reason NOTIFY changed)   // 一句中文，界面直接显示
    Q_PROPERTY(QVariantList clients READ clients NOTIFY changed) // {id,name,pid,official,keyboard,pointer,allowed,active,lastUsed}
public:
    static constexpr int kBurst = 200, kPerSecond = 200; // 每个使用者的限速
    static constexpr int kChordKeys = 8, kMoveLimit = 16384, kWheelLimit = 10;

    InputBroker(desktop::InputInjector& device, desktop::Session& session, QString folder, QObject* parent = nullptr);
    ~InputBroker() override;

    QString state() const;
    QString reason() const;
    QVariantList clients() const;
    Q_INVOKABLE void connectInput();     // 可能弹系统授权，只由用户操作触发
    Q_INVOKABLE void disconnectInput();  // 结束会话并清除凭据
    Q_INVOKABLE void setAllowed(const QString& id, bool on);

    void restore(); // 启动时静默恢复，不弹窗
    void attach(const QString& id, const QString& name, quint32 pid, Policy policy);
    void detach(const QString& id); // 进程退出或管道断开
    bool allowed(const QString& id) const;
    bool ready(const QString& id) const; // 已授权、未锁屏且允许
    // 返回空串表示已执行，否则为英文短码。data 只带授权状态。
    QString perform(const QString& id, const QJsonObject& arguments, QJsonObject* data = nullptr);
    QString perform(const QString& id, const QList<unsigned>& keys); // 组合键
    QList<QList<unsigned>> strokes(const QString& text);
    bool locked() const;
    bool busy() const;
    void setHoldLimit(int ms) { m_hold.setInterval(ms); }
    void setAskInterval(int ms) { m_askInterval = ms; }

signals:
    void changed();
    void lost(const QString& reason); // 授权被结束，一次授权内只发一次
    void showRequested(); // 使用者的界面要打开授权管理页

private:
    struct Client {
        QString name;
        quint32 pid = 0;
        Policy policy;
        QDateTime lastUsed;
        double tokens = kBurst;
        QElapsedTimer refill;
        bool halted = false;
        bool asked = false; // 非官方插件每次运行只能弹一次系统授权
        int keys = 0, pointer = 0, refused = 0;
    };
    void update();
    void touched();
    void releaseAll();
    void release(const QString& id);
    void forgetLegacy();
    bool legacy() const;
    void logUse(const QString& id, Client& client);

    desktop::InputInjector& m_device;
    desktop::Session& m_session;
    const QString m_folder;
    std::map<QString, Client> m_clients;
    QString m_owner;
    unsigned m_button = 0;
    QElapsedTimer m_lease, m_told;
    QTimer m_hold, m_notify;
    int m_askInterval = 10000; // 两次系统授权窗口至少隔这么久
    QString m_note;
    bool m_lost = false, m_granted = false;
};

// 主程序单例。首次调用给出数据目录；QML 里为 linuxInput。
InputBroker& broker(const QString& folder = {});

}
