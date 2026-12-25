#pragma once
// 桌面后端的公共约定，见 docs 中的桌面后端设计。
#include <QObject>
#include <QString>

namespace ws::desktop {

enum class State : quint8 { Ready, NeedsConsent, Unsupported, Failed };

struct Support {
    State state = State::Unsupported;
    const char* code = "no-backend"; // 英文短码，进日志和诊断包
    QString reason; // 中文一句话，界面直接显示
    explicit operator bool() const { return state == State::Ready || state == State::NeedsConsent; }
};

// 对象建在界面线程，信号也在界面线程发出。构造函数只探测，单次阻塞不超过 100 毫秒，不弹授权窗口。
struct Backend : QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual const char* name() const = 0;
    virtual Support support() const = 0; // 不阻塞，返回最近一次的结果
    virtual quint32 features() const { return 0; } // 各接口自己的 Feature 位
signals:
    void supportChanged(); // 服务重启、授权被撤销
};

}
