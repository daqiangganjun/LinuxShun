#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QRect>

#include <functional>

namespace ws::desktop {

struct Stream {
    int remote = -1; // PipeWire 描述符，-1 用默认连接
    quint32 node = 0;
    QRect covers; // 流实际覆盖的逻辑区域，大于所要区域时由取流方裁剪
    double scale = 1; // 调用前填：区域投放的输出倍率
    std::function<void()> lost; // 调用前填：投放中断时在后端的监视线程调用
};

// 连续取屏（录屏投放）。
struct ScreenCast : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "cast";
    static std::vector<Candidate<ScreenCast>> candidates();
    static std::unique_ptr<ScreenCast> none(Support why);
    enum Feature { Region = 1, Window = 2, CursorMetadata = 4 };
    // 在取流线程调用。返回对象析构即停止；失败返回空并写明 result。cursor：0 不含，1 嵌入，2 元数据。
    virtual std::unique_ptr<QObject> open(const QRect& region, const QByteArray& window, int cursor,
                                          Stream& stream, Support& result) = 0;
};

}
