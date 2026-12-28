#include "Info.h"
#include "FileManager.h"
#include "Report.h"
#include "Select.h"
#include "PackageConfig.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QFile>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QXmlStreamReader>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
QByteArray read(const QString& root, const QString& path)
{
    QFile file(root + path);
    return file.open(QIODevice::ReadOnly) ? file.read(1 << 16) : QByteArray();
}
QString field(const QByteArray& text, const char* key)
{
    for (const auto& line : text.split('\n')) {
        if (!line.startsWith(QByteArray(key) + '=')) continue;
        auto value = line.sliced(qstrlen(key) + 1).trimmed();
        if (value.size() > 1 && value.startsWith('"') && value.endsWith('"')) value = value.sliced(1, value.size() - 2);
        return QString::fromUtf8(value);
    }
    return {};
}
// 版本号只留数字和点，别处的内容不往外带。
QString number(const QString& text)
{
    static const QRegularExpression version(u"^\\d+(\\.\\d+)*"_s);
    return version.match(text.trimmed()).captured();
}
// metainfo 里最新的发布排在最前面。
QString released(const QString& root, const QStringList& files)
{
    for (const QString& file : files) {
        QXmlStreamReader xml(read(root, u"/usr/share/metainfo/"_s + file));
        while (!xml.atEnd())
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == u"release")
                return number(xml.attributes().value(u"version"_s).toString());
    }
    return {};
}
QString busDesktop()
{
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface()) return {};
    if (bus.interface()->isServiceRegistered(u"org.kde.KWin"_s)) return u"kde"_s;
    if (bus.interface()->isServiceRegistered(u"org.gnome.Shell"_s)) return u"gnome"_s;
    return {};
}
QString desktopId()
{
    const auto names = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower().split(u':', Qt::SkipEmptyParts);
    for (const QString& name : names) {
        if (name == u"kde" || name == u"gnome" || name == u"xfce" || name == u"lxqt" || name == u"mate" || name == u"sway"
            || name == u"labwc" || name == u"hyprland")
            return name;
        if (name == u"x-cinnamon" || name == u"cinnamon") return u"cinnamon"_s;
    }
    if (!names.isEmpty()) {
        static const QRegularExpression word(u"^[a-z0-9_-]{1,32}$"_s);
        return word.match(names.last()).captured();
    }
    return busDesktop();
}
QString desktopVersion(const QString& id, const QString& root)
{
    if (id == u"kde") {
        for (const char* file : {"/usr/share/wayland-sessions/plasma.desktop", "/usr/share/wayland-sessions/plasmawayland.desktop",
                 "/usr/share/xsessions/plasmax11.desktop", "/usr/share/xsessions/plasma.desktop"}) {
            if (const auto version = number(field(read(root, QString::fromLatin1(file)), "X-KDE-PluginInfo-Version")); !version.isEmpty())
                return version;
        }
        return released(root, {u"org.kde.plasmashell.metainfo.xml"_s});
    }
    if (id == u"gnome") {
        const auto xml = QString::fromUtf8(read(root, u"/usr/share/gnome/gnome-version.xml"_s));
        const auto part = [&](const QString& tag) {
            return QRegularExpression(u"<%1>(\\d+)</%1>"_s.arg(tag)).match(xml).captured(1);
        };
        if (const auto major = part(u"platform"_s); !major.isEmpty()) {
            const auto minor = part(u"minor"_s);
            return minor.isEmpty() ? major : major + u'.' + minor;
        }
        if (!root.isEmpty()) return {};
        auto ask = QDBusMessage::createMethodCall(u"org.gnome.Shell"_s, u"/org/gnome/Shell"_s,
            u"org.freedesktop.DBus.Properties"_s, u"Get"_s);
        ask << u"org.gnome.Shell"_s << u"ShellVersion"_s;
        const auto reply = QDBusConnection::sessionBus().call(ask, QDBus::Block, 100);
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
            return number(reply.arguments().first().value<QDBusVariant>().variant().toString());
    }
    return {};
}
QString windowManager(const QString& id)
{
    if (id == u"kde") return u"KWin"_s;
    if (id == u"gnome") return u"Mutter"_s;
    if (id == u"xfce") return u"Xfwm4"_s;
    if (id == u"sway") return u"Sway"_s;
    if (id == u"labwc") return u"labwc"_s;
    if (id == u"hyprland") return u"Hyprland"_s;
    return {};
}
QJsonObject named(const char* key, const QString& value, const QString& version)
{
    return {{QString::fromLatin1(key), value}, {u"version"_s, version}};
}
QJsonObject fileManagerFacts(const QString& root)
{
    const FileManager& backend = get<FileManager>();
    QString id = backend.support() ? QString::fromLatin1(backend.name()) : QString();
    if (id.isEmpty())
        for (const char* other : {"thunar", "nemo", "pcmanfm-qt", "pcmanfm", "caja"})
            if (!QStandardPaths::findExecutable(QString::fromLatin1(other)).isEmpty()) {
                id = QString::fromLatin1(other);
                break;
            }
    QString version;
    if (id == u"dolphin") version = released(root, {u"org.kde.dolphin.appdata.xml"_s, u"org.kde.dolphin.metainfo.xml"_s});
    else if (id == u"nautilus") version = released(root, {u"org.gnome.Nautilus.metainfo.xml"_s, u"org.gnome.Nautilus.appdata.xml"_s});
    return named("id", id, version);
}
}

QJsonObject basics(const QString& root)
{
    static QJsonObject kept;
    if (root.isEmpty() && !kept.isEmpty()) return kept;
    auto release = read(root, u"/etc/os-release"_s);
    if (release.isEmpty()) release = read(root, u"/usr/lib/os-release"_s);
    const QString id = desktopId();
    const QString version = desktopVersion(id, root);
    QString session = qEnvironmentVariable("XDG_SESSION_TYPE").toLower();
    if (session != u"wayland" && session != u"x11")
        session = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ? u"wayland"_s
            : !qEnvironmentVariableIsEmpty("DISPLAY") ? u"x11"_s : QString();
    const QString manager = windowManager(id);
    const QJsonObject facts {
        {u"os"_s, named("id", field(release, "ID"), field(release, "VERSION_ID"))},
        {u"kernel"_s, QSysInfo::kernelVersion()},
        {u"arch"_s, QSysInfo::currentCpuArchitecture()},
        {u"session"_s, session},
        {u"desktop"_s, named("id", id, version)},
        // KWin 与 Plasma、Mutter 与 GNOME 同版本发布；别的合成器读不到版本。
        {u"windowManager"_s, named("name", manager, id == u"kde" || id == u"gnome" ? version : QString())},
        {u"fileManager"_s, fileManagerFacts(root)},
        {u"linuxshun"_s, QStringLiteral(LINUXSHUN_VERSION)},
    };
    if (root.isEmpty()) kept = facts;
    return facts;
}

QJsonObject info(const QStringList& only)
{
    QJsonObject capabilities;
    for (const auto& value : report(only)) {
        const auto row = value.toObject();
        capabilities.insert(row[u"capability"_s].toString(),
            QJsonObject {{u"state"_s, row[u"state"_s]}, {u"backend"_s, row[u"backend"_s]}});
    }
    auto facts = basics();
    facts.insert(u"capabilities"_s, capabilities);
    return facts;
}

QJsonObject info()
{
    QStringList all;
    for (const auto& value : report()) all << value.toObject()[u"capability"_s].toString();
    return info(all);
}
}
