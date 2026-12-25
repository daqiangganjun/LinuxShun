#pragma once
#include <QKeySequence>
#include <QObject>
#include <QStringList>
#include <functional>

namespace ws::integration {
// 只在特定窗口有焦点时占用的全局快捷键。注册和注销都只发出、不等答复：
// 两者走同一条 D-Bus 连接，KWin 按发出的顺序处理，所以目标一变就补发注销，
// 在途的注册即使晚到，也会紧接着被撤销。
class FocusShortcut final : public QObject {
    Q_OBJECT
public:
    enum class State { Free, Pending, Held };
    FocusShortcut(const QString& action,const QString& title,const QKeySequence& key,QObject* parent);
    ~FocusShortcut() override;
    // refused：按键已被别的程序占用。目标改变后，晚到的答复不会再触发回调。
    void take(std::function<void()> triggered,std::function<void()> refused);
    void release();
    State state() const { return m_state; }
private slots:
    void pressed(const QString& component,const QString& action,qlonglong timestamp);
private:
    void enlist();
    const QStringList m_id;
    const QList<QKeySequence> m_keys;
    std::function<void()> m_triggered, m_refused;
    State m_state = State::Free;
    quint64 m_serial = 0;
};
// 程序崩溃时由守护进程调用，否则按键会一直被占用。
void releaseFocusShortcuts(const QString& component);
}
