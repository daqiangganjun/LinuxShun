#pragma once
#include "Backend.h"

#include <QPoint>
#include <QRect>
#include <QSize>

#include <functional>
#include <optional>

class QQuickWindow;
class QScreen;
class QWindow;

namespace ws::desktop {

// 浮动窗口的角色。改一部分时先用 role() 取当前值，再 apply()。
struct Role {
    enum Level { Background, Below, Top, Overlay };
    enum Keys { None, OnDemand, Exclusive };
    QString scope;
    // KWin 按 scope 决定窗口类型。dock 类型不播放缩放和淡入淡出动画，截图、贴图、录屏用它。
    static QString still() { return QStringLiteral("dock"); }
    Level level = Overlay;
    Keys keys = None;
    Qt::Edges anchors = Qt::TopEdge | Qt::LeftEdge; // 四边即铺满所在屏幕，空为居中
    bool passThrough = false; // 不接收输入
    QPoint offset; // 到所锚定边的距离（默认左、上），合成器的逻辑像素（Qt 侧缩放不为 1 时由调用方换算）
    QSize size; // 同上；无效为不改
    int reserve = -1; // -1 不理会面板，0 避开面板，大于 0 占用边缘
    bool activate = true; // 显示时请求激活
    bool keepWhenDismissed = false; // 合成器撤下表面时保留窗口
    bool activeScreen = false; // 显示在当前屏幕
};

// 取焦交接需要的主程序能力，都可以不给。
struct FocusHooks {
    std::function<void(const char* event, int value)> note; // 只收事件名和数字
    std::function<void()> returnFocus; // 把键盘还给原来的窗口
    // 之后用户切换到别的窗口时调用一次或多次，context 销毁即停。
    std::function<void(QObject* context, std::function<void()> switched)> watchSwitch;
    std::function<void(QQuickWindow*)> dismiss; // 没取到键盘的窗口该收起了
    std::function<bool()> isolated; // 隔离测试中允许注入故障
};

// 按下左键之后跟随指针拖动浮动窗口。位移与窗口自身位置无关。
struct DragTracking {
    virtual ~DragTracking() = default;
    virtual void prepare() = 0; // 指针进入前调用
    virtual void follow(QWindow* window, QPointF press, std::function<void()> step) = 0;
    virtual bool following(const QWindow* window) const = 0;
    virtual std::optional<QPointF> travel() const = 0; // 按下以来的位移，合成器逻辑像素
    virtual QPointF pointer() const = 0; // 指针的全局位置
    virtual void stop() = 0;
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
    virtual void apply(QWindow* window, QScreen* screen, const Role& role) = 0; // screen 为空时不换屏
    virtual Role role(QWindow*) const { return {}; }
    // 只改角色里的几项。
    void change(QWindow* window, const std::function<void(Role&)>& edit, QScreen* screen = nullptr)
    {
        auto next = role(window);
        edit(next);
        apply(window, screen, next);
    }
    virtual QPoint offset(QWindow* window) const = 0;
    virtual void commit(QWindow*) {} // 画面没有变化时让位置立即生效
    // owner 的位置改变时回调，context 销毁即停。
    virtual void followMoves(QWindow*, QObject*, std::function<void()>) {}
    // done(true) 在首帧提交后调用；传空函数表示只补取焦点。
    virtual void takeFocus(QQuickWindow* window, const QString& activationToken, std::function<void(bool)> done) = 0;
    virtual void dropFocus(QQuickWindow* window) = 0; // 交出键盘，窗口留着
    virtual void setFocusHooks(FocusHooks) {}
    virtual void focusHidden(QQuickWindow*) {}
    virtual void focusActivated(QQuickWindow*) {}
    virtual quint64 focusLosing(QQuickWindow*) const { return 0; } // 取到过焦点又丢失时的序号
    virtual void yieldFocus(QQuickWindow*) {} // 自己的普通窗口要打开，让出键盘
    virtual void watchKeyboard(QObject*) {} // 以合成器为准纠正键盘归属
    virtual void watchBubbles(QObject*) {} // 提示、气泡不抢键盘
    virtual DragTracking* drag() { return nullptr; }
    virtual QScreen* activeScreen() const = 0; // 不知道就返回主屏
    virtual QRect workArea(QScreen* screen) const = 0;
    virtual QWindow* watchWorkArea(QScreen*) { return nullptr; } // 返回的对象尺寸变化即工作区变化
    virtual void settle() {} // 启动时等合成器答复一次
};

}
