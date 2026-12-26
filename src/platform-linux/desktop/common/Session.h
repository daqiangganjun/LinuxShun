#pragma once
#include "../Session.h"

namespace ws::desktop {

struct SessionOptions {
    bool logindOnSessionBus = false; // 测试：logind 的信号从会话总线来
};

// org.freedesktop.ScreenSaver、logind 和 ext-idle-notify。缺哪个就少哪项 Feature。
std::unique_ptr<Session> makeSession(SessionOptions options = {});

}
