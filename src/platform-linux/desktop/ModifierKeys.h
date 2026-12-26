#pragma once
#include "Backend.h"

namespace ws::desktop {

// 修饰键状态。双击判断仍用上游 DoubleTapDetector。
struct ModifierKeys : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "modifiers";
    static std::vector<Candidate<ModifierKeys>> candidates();
    static std::unique_ptr<ModifierKeys> none(Support why);
    virtual Qt::KeyboardModifiers held() const = 0; // 任意线程
signals:
    // 时间戳取自读取线程，不受界面卡顿影响。
    void edge(Qt::Key key, bool down, quint64 steadyMs);
};

}
