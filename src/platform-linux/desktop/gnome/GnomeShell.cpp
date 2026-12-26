// GNOME 的系统动作与设置项：GSettings color-scheme、org.gnome.SessionManager、org.gnome.ScreenSaver、
// gnome-control-center 各面板的 desktop 文件。在 GNOME 50 上验证过。
// 总览、切换窗口和工作区、屏幕亮度没有公开接口，如实报告不支持。
#include "desktop/ShellControls.h"
#include "GSettings.h"
#include "core/SystemCatalog.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDir>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto saver = u"org.gnome.ScreenSaver"_s;
const auto manager = u"org.gnome.SessionManager"_s;
constexpr auto schema = "org.gnome.desktop.interface";

bool registered(const QString& service)
{
    auto* bus = QDBusConnection::sessionBus().interface();
    return bus && bus->isServiceRegistered(service);
}

class GnomeShell final : public ShellControls {
    Q_OBJECT
public:
    GnomeShell()
    {
        if (qgetenv("XDG_CURRENT_DESKTOP").split(':').contains("GNOME")) m_support = {State::Ready, "ok", {}};
        else m_support = {State::Unsupported, "no-gnome", u"当前桌面不是 GNOME。"_s};
        QDBusConnection::sessionBus().connect(u"org.freedesktop.portal.Desktop"_s, u"/org/freedesktop/portal/desktop"_s,
            u"org.freedesktop.portal.Settings"_s, u"SettingChanged"_s, this,
            SLOT(settingChanged(QString,QString,QDBusVariant)));
    }
    const char* name() const override { return "gnome"; }
    Support support() const override { return m_support; }

    Support can(Action action) const override
    {
        if (!m_support) return m_support;
        const Support ready {State::Ready, "ok", {}};
        switch (action) {
        case Action::ScreenOff:
            if (registered(saver)) return ready;
            return {State::Unsupported, "no-screensaver", u"没有找到 GNOME 的屏幕保护服务，无法熄屏。"_s};
        case Action::LogOut:
            if (registered(manager)) return ready;
            return {State::Unsupported, "no-session-manager", u"没有找到 GNOME 的会话服务，无法注销。"_s};
        default:
            return {State::Unsupported, "no-public-api", u"GNOME 没有提供切换窗口和工作区的公开接口。"_s};
        }
    }
    bool run(Action action) override
    {
        if (!can(action)) return false;
        QDBusMessage request;
        if (action == Action::ScreenOff) {
            request = QDBusMessage::createMethodCall(saver, u"/org/gnome/ScreenSaver"_s, saver, u"SetActive"_s);
            request << true;
        } else {
            // 0：由 GNOME 弹出确认框。
            request = QDBusMessage::createMethodCall(manager, u"/org/gnome/SessionManager"_s, manager, u"Logout"_s);
            request << 0u;
        }
        const auto reply = QDBusConnection::sessionBus().call(request, QDBus::Block, 1500);
        if (reply.type() == QDBusMessage::ErrorMessage) qWarning("Shell action failed: %s", qPrintable(reply.errorName()));
        return reply.type() == QDBusMessage::ReplyMessage;
    }

    std::optional<bool> dark() const override
    {
        if (!m_support) return {};
        const auto value = gnome::readString(schema, "color-scheme");
        if (!value) return {};
        return *value == u"prefer-dark";
    }
    bool setDark(bool on) override
    {
        return m_support && gnome::writeString(schema, "color-scheme", on ? "prefer-dark" : "default");
    }
    Support changeBrightness(int) override
    {
        if (!m_support) return m_support;
        return {State::Unsupported, "no-public-api", u"GNOME 没有提供调节亮度的公开接口，请用系统菜单里的亮度滑块。"_s};
    }

    void settings(std::vector<PlaceInfo>& places, const std::stop_token& stop) override
    {
        if (!m_support || QStandardPaths::findExecutable(u"gnome-control-center"_s).isEmpty()) return;
        static const QRegularExpression command(u"^gnome-control-center ([a-z0-9-]+)$"_s);
        QSet<QString> known;
        const auto locale = QLocale().name().toUtf8();
        for (const auto& dir : QStandardPaths::locateAll(QStandardPaths::ApplicationsLocation, QString(),
                                                         QStandardPaths::LocateDirectory)) {
            for (const auto& file : QDir(dir).entryInfoList({u"gnome-*-panel.desktop"_s}, QDir::Files)) {
                if (stop.stop_requested()) return;
                std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)> config(g_key_file_new(), g_key_file_unref);
                if (!g_key_file_load_from_file(config.get(), QFile::encodeName(file.absoluteFilePath()),
                        G_KEY_FILE_KEEP_TRANSLATIONS, nullptr)) continue;
                const auto take = [](char* p) {
                    const auto text = QString::fromUtf8(p);
                    g_free(p);
                    return text;
                };
                const auto value = [&](const char* key) {
                    return take(g_key_file_get_string(config.get(), "Desktop Entry", key, nullptr));
                };
                const auto match = command.match(value("Exec"));
                if (!match.hasMatch() || value("Hidden") == u"true" || known.contains(match.captured(1))) continue;
                PlaceInfo p;
                p.key = u"gnome/"_s + match.captured(1);
                p.name = take(g_key_file_get_locale_string(config.get(), "Desktop Entry", "Name", locale.constData(), nullptr));
                if (p.name.isEmpty()) continue;
                p.command = match.captured(0);
                p.kind = AppKind::Setting;
                p.page = true;
                p.icon = value("Icon");
                p.keywords = {match.captured(1), value("Name"), value("Name[zh_CN]")};
                p.keywords.removeAll(QString());
                places.push_back(std::move(p));
                known.insert(match.captured(1));
            }
        }
    }
    QStringList settingsCommand(const QString& id) const override
    {
        static const QRegularExpression command(u"^gnome-control-center ([a-z0-9-]+)$"_s);
        const auto match = command.match(id);
        if (!m_support || !match.hasMatch()) return {};
        return {u"gnome-control-center"_s, match.captured(1)};
    }
private slots:
    void settingChanged(const QString& space, const QString& key, const QDBusVariant&)
    {
        if (m_support && space == u"org.freedesktop.appearance" && key == u"color-scheme") emit darkChanged();
    }
private:
    Support m_support;
};
}
std::unique_ptr<ShellControls> makeGnomeShell() { return std::make_unique<GnomeShell>(); }
}
#include "GnomeShell.moc"
