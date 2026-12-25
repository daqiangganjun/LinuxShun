#include "Accessibility.h"
#include "Diagnostics.h"
#include <QCoreApplication>
#include <QDBusVariant>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <optional>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
const auto service=u"org.a11y.Bus"_s;
const auto object=u"/org/a11y/bus"_s;
const auto properties=u"org.freedesktop.DBus.Properties"_s;
const auto status=u"org.a11y.Status"_s;
const auto flag=u"IsEnabled"_s;
const auto reader=u"ScreenReaderEnabled"_s;
const auto choice=u"accessibility"_s;
const auto acquired=u"accessibilityOwned"_s;

QString fileName()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + u"/linuxshun/integration.ini"_s;
}

bool persist(bool requested, bool owned)
{
    if (QFileInfo(fileName()).isSymLink()) return false;
    QSettings settings(fileName(),QSettings::IniFormat);
    if (settings.status()!=QSettings::NoError) return false;
    settings.setValue(choice,requested);
    settings.setValue(acquired,owned);
    settings.sync();
    return settings.status()==QSettings::NoError;
}

std::optional<bool> read(const QString& name)
{
    auto call=QDBusMessage::createMethodCall(service,object,properties,u"Get"_s);
    call << status << name;
    QDBusReply<QDBusVariant> reply=QDBusConnection::sessionBus().call(call,QDBus::Block,500);
    if (!reply.isValid() || reply.value().variant().metaType()!=QMetaType::fromType<bool>()) return {};
    return reply.value().variant().toBool();
}

bool write(bool on)
{
    auto call=QDBusMessage::createMethodCall(service,object,properties,u"Set"_s);
    call << status << flag << QVariant::fromValue(QDBusVariant(on));
    return QDBusConnection::sessionBus().call(call,QDBus::Block,500).type()==QDBusMessage::ReplyMessage && read(flag)==on;
}
}

Accessibility& accessibility()
{
    static auto* state=new Accessibility(qApp);
    return *state;
}

Accessibility::Accessibility(QObject* parent) : QObject(parent)
{
    auto bus=QDBusConnection::sessionBus();
    bus.connect(service,object,properties,u"PropertiesChanged"_s,this,
        SLOT(statusChanged(QString,QVariantMap,QStringList)));
    auto* watcher=new QDBusServiceWatcher(service,bus,QDBusServiceWatcher::WatchForOwnerChange,this);
    connect(watcher,&QDBusServiceWatcher::serviceOwnerChanged,this,[this](const QString&,const QString&,const QString& owner) {
        if (!requested) return;
        if (owner.isEmpty()) {
            active=false;
            fail("service lost");
        } else if (!active) setEnabled(true);
    });
    connect(qApp,&QCoreApplication::aboutToQuit,this,[this]{release();});
    QSettings settings(fileName(),QSettings::IniFormat);
    if (settings.status()!=QSettings::NoError || QFileInfo(fileName()).isSymLink()) {
        fail("read settings");
        return;
    }
    requested=settings.value(choice,false).toBool();
    owned=settings.value(acquired,false).toBool();
    if (requested) setEnabled(true);
    else if (owned) release();
}

bool Accessibility::fail(const char* stage)
{
    qWarning("Accessibility integration failed at %s",stage);
    diagnostics::record(u"desktop-accessibility"_s,{{u"stage"_s,QString::fromLatin1(stage)}});
    message=tr("请检查 KDE 辅助功能服务和设置目录写入权限，再重试。");
    emit changed();
    return false;
}

bool Accessibility::setEnabled(bool on)
{
    if (!on) {
        if (!persist(false,owned)) return fail("save settings");
        requested=false;
        active=false;
        message.clear();
        emit changed();
        return release();
    }
    const auto before=read(flag);
    if (!before) return fail("query IsEnabled");
    // 在改动系统前留下归还记录，重启时不能把自己开启的状态当成原有状态。
    if (!persist(true,owned || !*before)) return fail("save settings");
    requested=true;
    owned=owned || !*before;
    if (!*before && !write(true)) {
        active=false;
        return fail("enable IsEnabled");
    }
    active=true;
    message.clear();
    emit changed();
    return true;
}

bool Accessibility::release()
{
    if (!owned) return true;
    const auto current=read(flag);
    if (!current) return fail("query before restore");
    if (*current) {
        const auto reading=read(reader);
        if (!reading) return fail("query screen reader");
        if (!*reading && !write(false)) return fail("restore IsEnabled");
    }
    owned=false;
    active=false;
    if (!persist(requested,false)) return fail("save restoration");
    return true;
}

void Accessibility::statusChanged(const QString& interface, const QVariantMap& values, const QStringList& invalidated)
{
    if (interface!=status || !requested) return;
    if (owned && values.value(reader).toBool()) {
        owned=false;
        if (!persist(requested,false)) fail("screen reader");
    }
    if (!values.contains(flag) && !invalidated.contains(flag)) return;
    const auto enabled=read(flag);
    const bool available=enabled.value_or(false);
    if (active==available) return;
    active=available;
    if (!available) {
        if (enabled && owned) { owned=false; persist(requested,false); }
        fail("external disable");
    } else {
        message.clear();
        emit changed();
    }
}
}
