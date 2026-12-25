#pragma once
#include "WindowDecor.h"
#include <memory>

namespace ws::decor {
// 阴影由合成器画。换桌面时实现这个接口；不支持时只剩细边框。
class Shadows {
public:
    virtual ~Shadows() = default;
    virtual bool apply(QWindow* window, Shadow level, int radius) = 0; // None 即撤掉
};
std::unique_ptr<Shadows> kwinShadows();
}
