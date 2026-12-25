#pragma once
#include <QObject>
#include <QString>
#include <functional>

// 插件密码和备份密码的保管。界面线程可以调用，最多等 1.5 秒；键的约定见 plugins/Vault.h。
namespace ws::credentials {
enum class Status { Ready, Missing, Locked, Unavailable, Failed };
Status status(); // 本线程最近一次读写的结果
QString problem(); // 对应的提示，没有问题时为空

// 作用域内，本线程遇到锁着的密码服务时弹出它自己的解锁窗口，至多一次。
// 只放在用户刚发起的操作里，且只在工作线程。
class Interactive {
public:
    explicit Interactive(bool on = true);
    ~Interactive();
};
// 需要时请用户解锁，不阻塞界面，在界面线程回调。problem 为空表示成功。
void save(QObject* context, const QString& plugin, const QString& key, const QString& value, std::function<void(QString problem)> done);

// 设置页用：保存过的密码现在读不到时说明原因，并提供解锁入口。
class Monitor final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)
    Q_PROPERTY(bool locked READ locked NOTIFY changed FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY changed FINAL)
public:
    static Monitor* instance(); // 界面线程
    ~Monitor() override;
    QString problem() const;
    bool locked() const;
    bool busy() const { return m_busy; }
    Q_INVOKABLE void unlock();
    void setSyncEnabled(bool on); // 剪贴板同步在自己的进程里存取密钥，由这里代为提示解锁
signals:
    void changed();
    void readable(); // 之前读不到，现在可以了
    void syncReadable(); // 同上，只指剪贴板同步的密钥
    void serviceChanged();
private:
    explicit Monitor(QObject* parent);
    void look(bool interactive = false);
    bool m_busy = false, m_sync = false;
};
}
