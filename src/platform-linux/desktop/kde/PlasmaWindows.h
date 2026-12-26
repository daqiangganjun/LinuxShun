#pragma once
// org_kde_plasma_window_management 与虚拟桌面协议的客户端。
#include "../WindowList.h"

namespace ws::desktop::kde {
std::unique_ptr<desktop::WindowList> makeWindowList();
}
