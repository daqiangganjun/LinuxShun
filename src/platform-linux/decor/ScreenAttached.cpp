// QML 的 Screen.devicePixelRatio 在 Wayland 分数缩放下是向上取整的整数（1.25、1.75 都是 2）。
// 构建时把它换成 WinScreen.devicePixelRatio：项所在窗口的真实倍率。
#include "WindowDecor.h"
#include <QEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <qqml.h>

namespace ws::decor {
namespace {
class ScreenRatio final : public QObject {
    Q_OBJECT
    Q_PROPERTY(qreal devicePixelRatio READ devicePixelRatio NOTIFY changed)
public:
    explicit ScreenRatio(QObject* attached) : QObject(attached)
    {
        QObject* at = attached;
        while (at && !qobject_cast<QQuickItem*>(at) && !qobject_cast<QQuickWindow*>(at)) at = at->parent();
        if (auto* item = qobject_cast<QQuickItem*>(at)) {
            connect(item, &QQuickItem::windowChanged, this, &ScreenRatio::follow);
            follow(item->window());
        } else {
            follow(qobject_cast<QQuickWindow*>(at));
        }
    }
    qreal devicePixelRatio() const { return m_ratio; }
    bool eventFilter(QObject*, QEvent* event) override
    {
        // 首次曝光和合成器给出的倍率都晚于创建。
        if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::Expose) update();
        return false;
    }
signals:
    void changed();
private:
    void follow(QQuickWindow* window)
    {
        if (m_window) {
            m_window->removeEventFilter(this);
            m_window->disconnect(this);
        }
        m_window = window;
        if (window) {
            window->installEventFilter(this);
            connect(window, &QWindow::screenChanged, this, &ScreenRatio::update);
        }
        update();
    }
    void update()
    {
        const qreal now = m_window && m_window->isExposed()
            ? m_window->effectiveDevicePixelRatio()
            : screenScale(m_window && m_window->screen() ? m_window->screen() : QGuiApplication::primaryScreen());
        if (qFuzzyCompare(now, m_ratio)) return;
        m_ratio = now;
        emit changed();
    }
    QPointer<QQuickWindow> m_window;
    qreal m_ratio = 0;
};

class WinScreen final : public QObject {
    Q_OBJECT
public:
    static ScreenRatio* qmlAttachedProperties(QObject* object) { return new ScreenRatio(object); }
};
}

void registerScreenRatio()
{
    // 单独的模块名：往 WinShun 里手工注册会让 Qt 跳过它自带的类型注册。
    qmlRegisterUncreatableType<WinScreen>("LinuxShun.Screen", 1, 0, "WinScreen", QStringLiteral("attached only"));
}
}
QML_DECLARE_TYPEINFO(ws::decor::WinScreen, QML_HAS_ATTACHED_PROPERTIES)

#include "ScreenAttached.moc"
