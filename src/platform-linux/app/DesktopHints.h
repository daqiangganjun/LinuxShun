#pragma once
// 当前桌面做不到的能力和替代办法，给设置页和首次启动的说明用。
#include <QObject>
#include <QString>

#include <functional>

namespace ws {
class DesktopHints : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString tapReason READ tapReason CONSTANT)
    Q_PROPERTY(QString clipboardReason READ clipboardReason CONSTANT)
public:
    static DesktopHints* instance();
    QString tapReason() const; // 空表示可用
    QString clipboardReason() const;
    static QString toggleCommand();
    Q_INVOKABLE void copyToggleCommand() const;
    Q_INVOKABLE void openKeyboardSettings() const;
    // 首次启动说明怎样呼出。bind 为空时不提供“绑定快捷键”。
    void showShortcutGuide(const QString& suggested, std::function<void()> bind);
private:
    using QObject::QObject;
};
}
