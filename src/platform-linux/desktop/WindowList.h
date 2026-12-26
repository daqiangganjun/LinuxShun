#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QList>
#include <QRect>

#include <optional>

namespace ws::desktop {

struct WindowInfo {
    enum Flag { Active = 1, Minimized = 2, Maximized = 4, FullScreen = 8, KeepAbove = 16,
                SkipTaskbar = 32, OnThisDesktop = 64, Movable = 128, Shell = 256 };
    QByteArray id, parent;
    QString app, title;
    qint64 pid = 0;
    QRect frame; // 逻辑坐标
    quint32 flags = 0;
    QRect client; // 不含边框的区域，不知道时为空
    quint64 order = 0; // 出现次序，单调递增且不复用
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
    virtual bool showingDesktop() const { return false; }
    virtual void sync() {} // 等到桌面已发来的状态都处理完，只在界面线程调用
    std::optional<WindowInfo> window(const QByteArray& id) const
    {
        for (auto& info : windows())
            if (info.id == id) return info;
        return {};
    }
    std::optional<WindowInfo> byOrder(quint64 order) const
    {
        for (auto& info : windows())
            if (info.order == order) return info;
        return {};
    }
signals:
    void changed();
    void activeChanged(const QByteArray& id);
    void moving(const QByteArray& id, bool active);
};

}
