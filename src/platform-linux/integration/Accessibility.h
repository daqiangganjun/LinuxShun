#pragma once

#include <QObject>
#include <QVariantMap>

namespace ws::integration {

// 主线程共用。插件只在用户明确同意后调用 setEnabled(true)。
class Accessibility final : public QObject {
    Q_OBJECT
public:
    bool enabled() const { return active; }
    QString problem() const { return message; }
    bool setEnabled(bool on);
    bool release();
signals:
    void changed();
private slots:
    void statusChanged(const QString& interface, const QVariantMap& values, const QStringList& invalidated);
private:
    friend Accessibility& accessibility();
    explicit Accessibility(QObject* parent);
    bool fail(const char* stage);
    bool requested = false;
    bool active = false;
    bool owned = false;
    QString message;
};

Accessibility& accessibility();
}
