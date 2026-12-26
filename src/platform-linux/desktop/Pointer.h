#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QPoint>

namespace ws::desktop {

// 指针位置与其下窗口。
struct Pointer : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "pointer";
    static std::vector<Candidate<Pointer>> candidates();
    static std::unique_ptr<Pointer> none(Support why);
    struct Sample {
        QPoint pos; // 逻辑坐标
        QByteArray window; // 指针下的窗口
        QByteArray atGuard; // guard() 那一点最上层的窗口
        quint64 steadyMs = 0;
    };
    virtual void track(QObject* user, bool on) = 0; // 按使用者计数，user 销毁即退出，没人用就停止
    virtual void guard(QPoint point) = 0; // 自动滚动核对选区中心最上层的窗口
    virtual Sample last() const = 0; // 任意线程
signals:
    void moved(const ws::desktop::Pointer::Sample& sample);
    void moving(const QByteArray& window, bool active); // 窗口开始、结束交互式移动
};

}
