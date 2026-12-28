#pragma once
#include "Backend.h"

#include <QList>

namespace ws::desktop {

// 按键与指针注入。授权状态见 support()。
struct InputInjector : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "input";
    static std::vector<Candidate<InputInjector>> candidates();
    static std::unique_ptr<InputInjector> none(Support why);
    virtual void enable(bool on) = 0; // 可能弹系统授权，只能由用户操作触发
    virtual bool send(const QList<unsigned>& evdevKeys) = 0;
    virtual QList<QList<unsigned>> strokes(const QString& text) = 0;
    virtual bool move(int dx, int dy) = 0;
    virtual bool click(int button, bool down, int wheel) = 0;
    virtual bool scrollSideways(int) { return false; } // 横向滚轮，正数向右
    virtual bool busy() const { return false; } // 正在等授权
signals:
    void failed(const QString& stage, const QString& problem, bool retrying);
};

}
