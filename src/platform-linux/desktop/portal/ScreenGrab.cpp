// org.freedesktop.portal.Screenshot（非交互）。首次由系统询问，之后按应用标识记住。
// 在 GNOME 50 上验证过。给的是整个桌面一张图，这里按屏切开；不能选择指针，也不能排除本程序的窗口。
#include "Portals.h"
#include "Portal.h"
#include "decor/WindowDecor.h"

#include <QApplication>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QUrl>

#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::portal {
namespace {
const auto interface = u"org.freedesktop.portal.Screenshot"_s;

class PortalGrab final : public desktop::ScreenGrab {
public:
    PortalGrab() : m_version(version(interface)) {}
    const char* name() const override { return "portal"; }
    desktop::Support support() const override
    {
        if (m_version) return {desktop::State::NeedsConsent, "needs-consent", {}};
        return {desktop::State::Unsupported, "no-screenshot-portal", u"当前桌面没有提供截图门户。"_s};
    }
    quint32 features() const override { return PerScreen; }

    void grab(const QList<QScreen*>& screens, bool, bool,
              std::function<void(QList<desktop::Shot>, desktop::Support)> done) override
    {
        request(screens, std::move(done), true);
    }
private:
    using Done = std::function<void(QList<desktop::Shot>, desktop::Support)>;

    // GNOME 只让当前有焦点的应用弹授权框。第一次从快捷键截图时我们没有窗口，先开一个小窗口请用户点一下。
    static bool askedBefore()
    {
        auto call = QDBusMessage::createMethodCall(u"org.freedesktop.impl.portal.PermissionStore"_s,
            u"/org/freedesktop/impl/portal/PermissionStore"_s, u"org.freedesktop.impl.portal.PermissionStore"_s, u"Lookup"_s);
        call << u"screenshot"_s << u"screenshot"_s;
        const auto reply = bus().call(call, QDBus::Block, 500);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return false;
        const auto entries = reply.arguments().first().value<QDBusArgument>();
        bool found = false;
        entries.beginMap();
        while (!entries.atEnd()) {
            QString app;
            QStringList granted;
            entries.beginMapEntry();
            entries >> app >> granted;
            entries.endMapEntry();
            found |= app == u"org.linuxshun.LinuxShun";
        }
        entries.endMap();
        return found;
    }
    void consent(const QList<QScreen*>& screens, Done done)
    {
        auto* dialog = new QDialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(u"LinuxShun"_s);
        auto* layout = new QVBoxLayout(dialog);
        auto* text = new QLabel(QCoreApplication::translate("ws::portal",
            "第一次截图需要系统授权。点“继续”后在系统弹框里选择允许，以后不再询问。"), dialog);
        text->setWordWrap(true);
        text->setMinimumWidth(360);
        layout->addWidget(text);
        auto* buttons = new QDialogButtonBox(dialog);
        auto* go = buttons->addButton(QCoreApplication::translate("ws::portal", "继续"), QDialogButtonBox::AcceptRole);
        auto* cancel = buttons->addButton(QCoreApplication::translate("ws::portal", "取消"), QDialogButtonBox::RejectRole);
        layout->addWidget(buttons);
        const auto finish = std::make_shared<Done>(std::move(done));
        const auto fail = [finish] {
            if (auto call = std::exchange(*finish, {})) call({}, denied());
        };
        QList<QPointer<QScreen>> wanted(screens.begin(), screens.end());
        QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::close);
        QObject::connect(dialog, &QObject::destroyed, dialog, fail);
        QObject::connect(go, &QPushButton::clicked, dialog, [this, dialog, go, wanted, finish] {
            go->setEnabled(false);
            QList<QScreen*> list;
            for (const auto& screen : wanted)
                if (screen) list << screen.data();
            // 这一张拍到了小窗口，只用来换授权，关掉窗口后重拍。
            request(list, [this, dialog = QPointer(dialog), list, finish](QList<desktop::Shot> shots, desktop::Support support) {
                auto done = std::exchange(*finish, {});
                if (dialog) dialog->close();
                if (!done) return;
                if (shots.isEmpty()) return done({}, support);
                QTimer::singleShot(400, qApp, [this, list, done = std::move(done)] { request(list, done, false); });
            }, false);
        });
        // 应用标识要和登记的一致，系统才认得有焦点的是发请求的应用。
        const auto previous = QGuiApplication::desktopFileName();
        QGuiApplication::setDesktopFileName(u"org.linuxshun.LinuxShun"_s);
        dialog->show();
        dialog->activateWindow();
        QGuiApplication::setDesktopFileName(previous);
    }
    static desktop::Support denied()
    {
        return {desktop::State::Failed, "screenshot-denied",
                u"系统没有给出截图。请在系统设置的应用权限里允许 LinuxShun 截屏后重试。"_s};
    }
    void request(const QList<QScreen*>& screens, Done done, bool mayAsk)
    {
        const auto started = QDateTime::currentDateTime().addSecs(-1);
        QList<QPointer<QScreen>> wanted(screens.begin(), screens.end());
        // 回调要回到调用线程，挂在一个本线程的临时对象上。
        auto* context = new QObject;
        Request::call(context, interface, u"Screenshot"_s, {QString()}, {{u"interactive"_s, false}}, 120000,
            [this, context, wanted, screens, started, mayAsk, done = std::move(done)](uint status, const QVariantMap& results) {
                context->deleteLater();
                if (status && mayAsk && qobject_cast<QApplication*>(qApp) && !askedBefore()) return consent(screens, done);
                const auto path = QUrl(results.value(u"uri"_s).toString()).toLocalFile();
                if (status || path.isEmpty()) {
                    done({}, denied());
                    return;
                }
                QImage whole = QImageReader(path).read();
                // 这张图是为本次请求生成的，读完即删；只删本人的新文件。
                const QFileInfo file(path);
                if (file.isFile() && !file.isSymLink() && file.ownerId() == getuid() && file.lastModified() >= started)
                    QFile::remove(path);
                QRect bounds;
                for (auto* screen : QGuiApplication::screens()) bounds |= screen->geometry();
                if (whole.isNull() || bounds.isEmpty()) {
                    done({}, {desktop::State::Failed, "screenshot-unreadable", u"读不到系统给出的截图。"_s});
                    return;
                }
                const double factor = double(whole.width()) / bounds.width();
                QList<desktop::Shot> shots;
                for (const auto& screen : wanted) {
                    if (!screen) break;
                    const auto logical = screen->geometry();
                    const auto at = logical.topLeft() - bounds.topLeft();
                    const QRect part(qRound(at.x() * factor), qRound(at.y() * factor),
                                     qRound(logical.width() * factor), qRound(logical.height() * factor));
                    auto image = whole.copy(part);
                    // 合成图按最大倍率绘制，倍率较小的屏缩回它自己的物理像素。
                    const double scale = decor::screenScale(screen);
                    const QSize native = (QSizeF(logical.size()) * scale).toSize();
                    double used = factor;
                    if (scale < factor && std::abs(image.width() - native.width()) > 2) {
                        image = image.scaled(native, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                        used = scale;
                    }
                    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                    shots.append({screen, logical, used, std::move(image)});
                }
                done(std::move(shots), {desktop::State::Ready, "ok", {}});
            });
    }
    const uint m_version;
};
}
std::unique_ptr<desktop::ScreenGrab> makeScreenGrab() { return std::make_unique<PortalGrab>(); }
}
