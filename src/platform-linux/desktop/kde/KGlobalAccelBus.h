#pragma once
// org.kde.kglobalaccel 的客户端（不链接 libKF6GlobalAccel）。除 hotkeys() 外任意线程可调。
#include "desktop/Hotkeys.h"

#include <optional>

namespace ws::desktop {
// 组件名取应用属性 hotkeyComponent，缺省为桌面文件名；显示名取 hotkeyComponentName。
std::unique_ptr<Hotkeys> makeKGlobalAccel();
}

namespace ws::desktop::accel {
using Keys = QList<QKeySequence>;
struct Info { QString unique, name, component, componentName, context; };

QStringList actionId(const QString& component, const QString& action, const QString& componentName = {},
                     const QString& title = {});
// D-Bus 参数里的键位（a(ai)）。
QVariant wire(const Keys& keys);
std::optional<Keys> unwire(const QVariant& value);
std::optional<Keys> keys(const QStringList& id, int timeoutMs = 3000);
bool setForeignKeys(const QStringList& id, const Keys& keys, int timeoutMs = 3000);
std::optional<bool> available(const QKeySequence& key, const QString& component = {});
std::optional<QList<Info>> holders(const QKeySequence& key);
bool componentActive(const QString& component);
void unregister(const QString& component, const QString& action, int timeoutMs = 0); // 0 为只发不等
// 放开按键但保留配置，不再转发触发。
void detach(const QString& component, const QString& action);
}
