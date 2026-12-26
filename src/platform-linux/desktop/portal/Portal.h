#pragma once
// xdg-desktop-portal 的公共部分：独立的总线连接、应用标识登记（host Registry）和带 Response 的调用。
// 门户后端共用；接口见 https://flatpak.github.io/xdg-desktop-portal/ 。
#include <QDBusConnection>
#include <QObject>
#include <QVariantMap>

#include <functional>

namespace ws::portal {
// 专用连接：Registry 只接受还没调用过其他门户接口的连接，Qt 自己会用默认连接访问门户。
QDBusConnection bus();
uint version(const QString& interface); // 0 为没有这个接口，最多阻塞 100 毫秒
QString token(); // handle_token 与会话名

// 一次门户调用。options 总是最后一个参数；done 恰好一次，在调用线程；0 成功，1 用户取消，2 其他失败。
class Request final : public QObject {
    Q_OBJECT
public:
    using Done = std::function<void(uint status, const QVariantMap& results)>;
    static void call(QObject* context, const QString& interface, const QString& method, QVariantList arguments,
                     QVariantMap options, int timeoutMs, Done done);
private slots:
    void response(uint status, const QVariantMap& results);
private:
    Request(QObject* context, Done done) : QObject(context), m_done(std::move(done)) {}
    void finish(uint status, const QVariantMap& results);
    Done m_done;
    QString m_path;
};
void closeSession(const QString& session);
}
