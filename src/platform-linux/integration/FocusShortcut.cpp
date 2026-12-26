#include "FocusShortcut.h"
#include "Desktop.h"
#include "desktop/Select.h"
#include "desktop/kde/KGlobalAccelBus.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
const auto service=u"org.kde.kglobalaccel"_s;
QDBusMessage method(const QString& name,const QVariantList& arguments)
{
    auto message=QDBusMessage::createMethodCall(service,u"/kglobalaccel"_s,u"org.kde.KGlobalAccel"_s,name);
    message.setArguments(arguments);
    return message;
}
}

FocusShortcut::FocusShortcut(const QString& action,const QString& title,const QKeySequence& key,QObject* parent)
    : QObject(parent), m_id{instanceId(),action,u"LinuxShun"_s,title}, m_keys{key}
{
    auto bus=QDBusConnection::sessionBus();
    bus.connect(service,{},u"org.kde.kglobalaccel.Component"_s,u"globalShortcutPressed"_s,{m_id[0],action},{},
        this,SLOT(pressed(QString,QString,qlonglong)));
    // 上次异常退出可能留下占用。
    bus.send(method(u"unregister"_s,{m_id[0],m_id[1]}));
    auto* watcher=new QDBusServiceWatcher(service,bus,QDBusServiceWatcher::WatchForOwnerChange,this);
    connect(watcher,&QDBusServiceWatcher::serviceOwnerChanged,this,[this](const QString&,const QString&,const QString& owner) {
        if (m_state!=State::Free && !owner.isEmpty()) enlist();
    });
}

FocusShortcut::~FocusShortcut()
{
    if (m_state==State::Free) return;
    // 退出途中不再有事件循环，等到答复才能确认消息已经送出。
    QDBusConnection::sessionBus().call(method(u"unregister"_s,{m_id[0],m_id[1]}),QDBus::Block,500);
}

void FocusShortcut::take(std::function<void()> triggered,std::function<void()> refused)
{
    auto& hotkeys=desktop::get<desktop::Hotkeys>();
    if (m_state!=State::Free || !(hotkeys.features() & desktop::Hotkeys::Transient)) return;
    m_triggered=std::move(triggered);
    m_refused=std::move(refused);
    enlist();
}

void FocusShortcut::enlist()
{
    m_state=State::Pending;
    auto bus=QDBusConnection::sessionBus();
    bus.send(method(u"doRegister"_s,{m_id}));
    constexpr uint present=2, noAutoloading=4;
    auto* reply=new QDBusPendingCallWatcher(bus.asyncCall(
        method(u"setShortcutKeys"_s,{m_id,desktop::accel::wire(m_keys),present|noAutoloading})),this);
    connect(reply,&QDBusPendingCallWatcher::finished,this,[this,stamp=++m_serial](QDBusPendingCallWatcher* call) {
        call->deleteLater();
        if (stamp!=m_serial) return;
        const auto reply=call->reply();
        const auto assigned=desktop::accel::unwire(reply.arguments().value(0));
        if (assigned && *assigned==m_keys) {
            m_state=State::Held;
            return;
        }
        const auto refused=m_refused;
        release();
        if (assigned) refused();
        else qWarning().noquote()<<"Focus shortcut was not registered:"<<m_id[1]<<reply.errorName();
    });
}

void FocusShortcut::release()
{
    if (m_state==State::Free) return;
    ++m_serial;
    m_state=State::Free;
    m_triggered={};
    m_refused={};
    QDBusConnection::sessionBus().send(method(u"unregister"_s,{m_id[0],m_id[1]}));
}

void FocusShortcut::pressed(const QString& component,const QString& action,qlonglong)
{
    if (m_state==State::Free || component!=m_id[0] || action!=m_id[1]) return;
    const auto triggered=m_triggered;
    triggered();
}

void releaseFocusShortcuts(const QString& component)
{
    for (const auto& action : {u"open82"_s,u"open83"_s})
        QDBusConnection::sessionBus().call(method(u"unregister"_s,{component,action}),QDBus::Block,1000);
}
}
