#pragma once
// 桌面后端的公共约定，见 docs 中的桌面后端设计。
#include <QObject>
#include <QString>

#include <memory>
#include <vector>

namespace ws::desktop {

enum class State : quint8 { Ready, NeedsConsent, Unsupported, Failed };

struct Support {
    State state = State::Unsupported;
    const char* code = "no-backend"; // 英文短码，进日志和诊断包
    QString reason; // 中文一句话，界面直接显示
    explicit operator bool() const { return state == State::Ready || state == State::NeedsConsent; }
};

// 每种能力一个接口头文件，各自声明：
//   static constexpr const char* kId         能力名，用于强制变量和诊断
//   static std::vector<Candidate<T>> candidates()  从专用到通用的候选表，在 candidates/<能力>.cpp
//   static std::unique_ptr<T> none(Support)        全部不可用时的实现（none/Stubs.h）
// 使用者经 Select.h 的 get<T>() 取得。
template<class T> struct Candidate {
    const char* name;
    std::unique_ptr<T> (*make)();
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
