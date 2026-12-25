#pragma once
#include "../SecretStore.h"

#include <memory>

namespace ws::desktop {

struct SecretServiceOptions {
    QString address; // 空为会话总线
    int answerMs = 5'000; // 等服务应答
    int promptMs = 180'000; // 等用户在解锁窗口里操作
};

// org.freedesktop.secrets 标准接口，GNOME Keyring、KWallet、KeePassXC 都提供。
std::unique_ptr<SecretStore> makeSecretService(SecretServiceOptions options = {});

}
