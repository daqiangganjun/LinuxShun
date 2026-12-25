// 上游 platform/Credentials.h 的 Linux 实现。
#include "ShareLogin.h"
#include "platform/Credentials.h"
#include "Vault.h"
#include "Login.h"
#include "Logins.h"
#include "RemoteFs.h"
#include "Unc.h"
#include "WebDav.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QGuiApplication>
#include <QMutex>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QThread>

#include <algorithm>
#include <functional>

using namespace Qt::StringLiterals;
namespace ws::credentials {
namespace {
QMutex mutex;
QString unsaved;
std::wstring asked; // 界面线程

QString text(const char* source) { return QCoreApplication::translate("ShareLogin", source); }

// 密钥服务的调用会阻塞，放到工作线程，界面照常响应。
void inBackground(const std::function<void()>& work)
{
    QEventLoop loop;
    const std::unique_ptr<QThread> thread(QThread::create(work));
    QObject::connect(thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
    thread->start();
    loop.exec();
    thread->wait();
}

// 共享的密码与插件密钥走同一套规则：登录时已打开的密钥环静默接通，锁着时不弹窗。
class Secrets final : public desktop::SecretStore {
    vault::Vault m_vault;
public:
    const char* name() const override { return "vault"; }
    desktop::Support support() const override { return {desktop::State::Ready, "ok", {}}; }
    std::optional<QByteArray> read(const QString& key, desktop::Support& result) override { return m_vault.read(key, result); }
    bool write(const QString& key, const QByteArray& value, desktop::Support& result) override { return m_vault.write(key, value, result); }
    QStringList keys(const QString& prefix, desktop::Support& result) override { return m_vault.keys(prefix, result); }
    bool unlock(desktop::Support& result) override { return m_vault.unlock(result); }
};

bool loopback(std::wstring_view host)
{
    return host.starts_with(L"127.") || host.starts_with(L"localhost");
}
}

Entered::~Entered()
{
    std::ranges::fill(password, L'\0');
}

QString saveProblem()
{
    QMutexLocker lock(&mutex);
    return std::exchange(unsaved, {});
}

void askFor(std::wstring_view host) { asked = host; }

void installNetwork()
{
    net::install();
    // 到进程结束都不销毁：检查服务器的线程可能还在读取登录信息。
    static auto* const secrets = new std::shared_ptr<desktop::SecretStore>(std::make_shared<Secrets>());
    net::setLoginStore(net::makeLoginStore(*secrets));
}

bool prompt(HWND owner, const std::wstring& caption, const std::wstring&, unsigned long error, std::wstring_view user, Entered& entered)
{
    const auto server = QString::fromStdWString(caption); // 上游已按界面语言写好："连接到 nas"
    QPointer<QQuickWindow> window;
    for (auto* const candidate : QGuiApplication::allWindows())
        if (candidate->handle() && candidate->winId() == reinterpret_cast<WId>(owner)) window = qobject_cast<QQuickWindow*>(candidate);
    auto* const engine = window ? qmlEngine(window) : nullptr;
    if (!engine) { qWarning("No window for the share login"); return false; }

    const auto store = net::loginStore();
    const std::wstring host = asked;
    QString cannotSave;
    if (!store) cannotSave = text("没有可用的密钥服务。");
    else {
        // 用户点了“登录”，这时才允许弹出系统的解锁窗口。已经保存过的解锁后直接使用。
        net::LoginStore::Result state;
        net::Login saved;
        const auto name = QString::fromStdWString(host);
        inBackground([&] {
            state = store->load(name, saved);
            if (state.status == net::LoginStore::Status::Locked && store->unlock()) state = store->load(name, saved);
        });
        if (!window) return false;
        if (state && error == 0 && !saved.user.isEmpty()) {
            net::retryLogins();
            entered.user = saved.user.toStdWString();
            entered.password = saved.password.toStdWString();
            return true;
        }
        if (state.status == net::LoginStore::Status::Unavailable || state.status == net::LoginStore::Status::Failed
            || state.status == net::LoginStore::Status::Locked)
            cannotSave = state.reason;
    }

    QQmlComponent component(engine, u"LinuxShun"_s, u"ShareLogin"_s);
    const auto dav = webdav::parseHost(host);
    std::unique_ptr<QObject> made(component.createWithInitialProperties({
        {u"heading"_s, server},
        {u"message"_s, text("输入服务器上的账户，例如 NAS 的用户名和密码。")},
        {u"problem"_s, error ? text("用户名或密码不正确，请重新输入。") : QString()},
        {u"warning"_s, dav && !dav->tls && !loopback(host) ? text("这个地址没有加密，密码会以明文传送。服务器支持时请改用 https 地址。") : QString()},
        {u"saveProblem"_s, cannotSave},
    }));
    auto* const dialog = qobject_cast<QQuickItem*>(made.get());
    if (!dialog) {
        qWarning("Cannot create the share login (%ls)", qUtf16Printable(component.errorString()));
        return false;
    }
    dialog->setParentItem(window->contentItem());
    dialog->setProperty("user", QString::fromWCharArray(user.data(), qsizetype(user.size())));
    QMetaObject::invokeMethod(dialog, "begin");

    QEventLoop wait;
    QObject::connect(dialog, SIGNAL(closed()), &wait, SLOT(quit())); // 信号来自 QML，按名称连接
    QObject::connect(window, &QWindow::visibleChanged, &wait, [&](bool shown) { if (!shown) wait.quit(); });
    QObject::connect(window, &QObject::destroyed, &wait, &QEventLoop::quit);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, &wait, &QEventLoop::quit);
    QPointer<QObject> alive(dialog);
    wait.exec();
    if (!alive) {
        (void)made.release(); // 已随窗口销毁
        return false;
    }
    if (!dialog->property("done").toBool()) return false;
    entered.user = dialog->property("user").toString().trimmed().toStdWString();
    entered.password = dialog->property("password").toString().toStdWString();
    entered.save = cannotSave.isEmpty() && dialog->property("save").toBool();
    return !entered.user.empty();
}

unsigned long connect(std::wstring_view path, const Entered& entered)
{
    const std::wstring host(unc::host(path));
    if (host.empty()) return ERROR_BAD_NETPATH;
    const net::Login login {QString::fromStdWString(entered.user), QString::fromStdWString(entered.password)};
    const auto before = net::login(host);
    net::useLogin(host, login);
    const unsigned long error = net::checkLogin(path);
    if (error == ERROR_LOGON_FAILURE || error == ERROR_NOT_AUTHENTICATED || error == ERROR_ACCESS_DENIED) {
        // 不对的密码不留下，后台核对也不再用它去试，免得账户被锁。
        if (before) net::useLogin(host, *before);
        else net::forgetLogin(host);
        return error == ERROR_ACCESS_DENIED ? error : ERROR_LOGON_FAILURE;
    }
    if (error != NO_ERROR || !entered.save) return error;
    const auto store = net::loginStore();
    if (!store) return NO_ERROR;
    const auto name = QString::fromStdWString(host);
    auto saved = store->save(name, login);
    if (saved.status == net::LoginStore::Status::Locked && store->unlock()) saved = store->save(name, login);
    if (!saved) {
        QMutexLocker lock(&mutex);
        unsaved = text("已登录，但没有保存密码：%1本次运行期间有效，下次启动需要重新登录。").arg(saved.reason);
    }
    return NO_ERROR;
}
}
