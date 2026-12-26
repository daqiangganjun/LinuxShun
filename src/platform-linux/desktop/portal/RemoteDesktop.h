#pragma once
// RemoteDesktop 门户的授权会话，按键注入和长截图自动滚动共用。
// 授权凭据持久保存，下次由门户静默恢复，不再询问。
#include <QDBusConnection>
#include <QObject>
#include <QVariantMap>

namespace ws::portal {
// 凭据文件只接受本人独占的普通文件。
bool safeToken(const QString& path);
void forgetToken(const QString& path);

class RemoteDesktop final : public QObject {
    Q_OBJECT
public:
    enum Device : unsigned { Keyboard = 1, Pointer = 2 };
    RemoteDesktop(QObject* parent, QString service, QString tokenPath, Device device, int callTimeout = -1);
    ~RemoteDesktop() override; // 关闭请求和会话
    void start();
    void cancelRequest(); // 放弃进行中的请求；会话保留，继续接收撤销通知
    void close(); // 连会话一起放弃
    const QString& session() const { return m_session; }
signals:
    void granted(bool saved); // saved 为假：授权仅本次运行有效
    void failed(const QString& stage);
    void closed(); // 授权被撤销或门户结束了会话
private slots:
    void response(uint status, const QVariantMap& values);
    void sessionClosed();
private:
    void ask(const QString& step, QVariantMap options);
    QDBusConnection m_bus = QDBusConnection::sessionBus();
    const QString m_service, m_token;
    const Device m_device;
    const int m_timeout;
    QString m_request, m_session, m_method;
};
}
