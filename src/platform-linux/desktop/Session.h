#pragma once
#include "Backend.h"

#include <functional>

namespace ws::desktop {

// 空闲、锁屏、休眠。
struct Session : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "session";
    static std::vector<Candidate<Session>> candidates();
    static std::unique_ptr<Session> none(Support why);
    enum Feature { Idle = 1, Lock = 2, Sleep = 4 }; // Sleep：休眠与关机通知
    virtual bool locked() const = 0; // 任意线程；状态未知时返回 false
    virtual bool active() const { return true; } // 本会话在前台；未知时当作在
    // 空闲 ms 毫秒后回调 true，之后有活动回调 false。inputOnly 不受播放视频等抑制影响。owner 销毁即取消。
    virtual void watchIdle(QObject* owner, int ms, std::function<void(bool idle)> changed, bool inputOnly = false) = 0;
    // 阻止休眠（screen 为真时阻止熄屏和锁屏），owner 销毁即释放。
    virtual bool inhibit(QObject* owner, bool screen) = 0;
signals:
    void lockedChanged(bool locked); // 只在变化时发出
    void deactivated(); // 系统要求锁定，或本会话被切走
    void activeChanged(bool active); // 本会话切走或切回
    void sleeping(bool active);
    void shuttingDown();
};

}
