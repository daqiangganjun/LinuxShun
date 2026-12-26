#pragma once
#include "Backend.h"

#include <QPoint>
#include <QRect>

#include <functional>

class QQuickWindow;
class QScreen;
class QWindow;

namespace ws::desktop {

// 浮动窗口的角色。
struct Role {
    enum Level { Below, Top, Overlay };
    enum Keys { None, OnDemand, Exclusive };
    QString scope;
    Level level = Overlay;
    Keys keys = None;
    bool fill = false; // 铺满所在屏幕
    bool passThrough = false; // 不接收输入
    QPoint offset; // 相对所在屏幕左上角，逻辑像素
};

// 浮动窗口、取焦和屏幕摆放。
struct Overlays : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "overlays";
    static std::vector<Candidate<Overlays>> candidates();
    static std::unique_ptr<Overlays> none(Support why);
    enum Feature { Position = 1, AbovePanels = 2, TakeKeys = 4, PassThrough = 8 };
    virtual void apply(QWindow* window, QScreen* screen, const Role& role) = 0;
    virtual QPoint offset(QWindow* window) const = 0;
    virtual void takeFocus(QQuickWindow* window, const QString& activationToken, std::function<void(bool)> done) = 0;
    virtual void dropFocus(QQuickWindow* window) = 0;
    virtual QScreen* activeScreen() const = 0; // 不知道就返回主屏
    virtual QRect workArea(QScreen* screen) const = 0;
};

}
