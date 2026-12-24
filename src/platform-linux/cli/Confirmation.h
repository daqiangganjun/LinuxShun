#pragma once
#include "BootTime.h"
#include <QQuickWindow>
#include <QTimer>

namespace ws::mcp {
inline bool confirmationExpired(QQuickWindow* window)
{
    if (!window) return true;
    const auto now=bootMillis();
    return now<0 || now>=window->property("mcpDeadline").toLongLong();
}

// QML 负责显示倒计时。独立监视关闭、销毁及唤醒，最终点击也必须重验截止时间。
template<typename Close>
void watchConfirmation(QObject* receiver,QQuickWindow* window,int seconds,Close close)
{
    const auto now=bootMillis();
    window->setProperty("mcpDeadline",now<0?0:now+seconds*1000);
    auto* timer=new QTimer(window);
    QObject::connect(timer,&QTimer::timeout,receiver,[window,close] {
        if (confirmationExpired(window)) close(-1);
    });
    QObject::connect(window,&QWindow::visibleChanged,receiver,[close](bool visible) {
        if (!visible) close(0);
    });
    QObject::connect(window,&QObject::destroyed,receiver,[close] { close(0); });
    timer->start(100);
}
}
