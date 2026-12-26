#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QList>
#include <QRect>

namespace ws::desktop {

struct WindowInfo {
    enum Flag { Active = 1, Minimized = 2, Maximized = 4, FullScreen = 8, KeepAbove = 16,
                SkipTaskbar = 32, OnThisDesktop = 64, Movable = 128, Shell = 256 };
    QByteArray id, parent;
    QString app, title;
    qint64 pid = 0;
    QRect frame; // 逻辑坐标
    quint32 flags = 0;
};

// 窗口列表与操作。
struct WindowList : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "windows";
    static std::vector<Candidate<WindowList>> candidates();
    static std::unique_ptr<WindowList> none(Support why);
    enum Feature { Geometry = 1, Stacking = 2, Pid = 4, KeepAbove = 8, Move = 16, ShowDesktop = 32 };
    enum class Action { Activate, Close, ToggleMinimize, ToggleMaximize, ToggleKeepAbove, StartMove };
    virtual QList<WindowInfo> windows() const = 0; // 顶层在前；任意线程可取快照
    virtual bool request(const QByteArray& id, Action action, const QString& activationToken = {}) = 0;
    virtual void showDesktop(bool on) = 0;
signals:
    void changed();
    void activeChanged(const QByteArray& id);
    void moving(const QByteArray& id, bool active);
};

}
