#include "RemoteInput.h"
#include "desktop/Select.h"
#include "desktop/Session.h"
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusPendingCallWatcher>
#include <QDBusUnixFileDescriptor>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSocketNotifier>
#include <QUuid>
#include <libei.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
bool safeFile(const QString& path)
{
    struct stat st{};
    if (lstat(QFile::encodeName(path),&st)) return errno==ENOENT;
    return S_ISREG(st.st_mode) && st.st_nlink==1 && st.st_uid==getuid() && !(st.st_mode&0077);
}
const QString service = u"org.freedesktop.portal.Desktop"_s;
const QString portal = u"/org/freedesktop/portal/desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
const QString request = u"org.freedesktop.portal.Request"_s;
const QString sessionInterface = u"org.freedesktop.portal.Session"_s;
QString handle() { return u"linuxshun_"_s + QUuid::createUuid().toString(QUuid::Id128); }

}
RemoteInput::RemoteInput(QObject* parent,QString path,Capability capability,std::function<QString(bool)> problem)
    : QObject(parent),tokenPath(std::move(path)),pointer(capability==Capability::Pointer),problemText(std::move(problem))
{
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] { failed("timeout"); });
    auto& desktopSession=desktop::get<desktop::Session>();
    locked=desktopSession.locked();
    connect(&desktopSession,&desktop::Session::lockedChanged,this,&RemoteInput::lockChanged);
}

RemoteInput::~RemoteInput() { reset(); }
bool RemoteInput::available() const { return device != nullptr; }
bool RemoteInput::busy() const { return timeout.isActive(); }
QString RemoteInput::problem() const { return message; }
void RemoteInput::enable(bool on)
{
    retries=0;
    reconnect=false;
    start(on);
}

void RemoteInput::start(bool on)
{
    reconnect=false;
    reset();
    if (on && locked) {reconnect=true;return;}
    message.clear();
    if (!on) {
        if (QFile::exists(tokenPath) && (!safeFile(tokenPath) || !QFile::remove(tokenPath)))
            message = tr("未能清除输入授权记录，请检查数据目录权限。");
        emit changed();
        return;
    }
    timeout.start(60000);
    emit changed();
    ask(u"CreateSession"_s, {{u"session_handle_token"_s,handle()}});
}

bool RemoteInput::isTerminal(const QString& name)
{
    static const QStringList terminals{u"konsole"_s,u"yakuake"_s,u"kitty"_s,u"alacritty"_s,u"wezterm"_s,
        u"terminal"_s,u"gnome-terminal"_s,u"xfce4-terminal"_s,u"tilix"_s,u"foot"_s,u"ghostty"_s,u"ptyxis"_s};
    return terminals.contains(name);
}

QList<QList<unsigned>> RemoteInput::strokes(const QString& text)
{
    QList<QList<unsigned>> out;
    if (pointer || !device || locked) return out;
    auto* map=ei_device_keyboard_get_keymap(device);
    auto* context=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context) return {};
    xkb_keymap* layout=nullptr;
    if (map && ei_keymap_get_type(map)==EI_KEYMAP_TYPE_XKB && ei_keymap_get_size(map)<(4u<<20)) {
        QByteArray keys(int(ei_keymap_get_size(map)),0);
        if (::pread(ei_keymap_get_fd(map),keys.data(),keys.size(),0)==keys.size())
            layout=xkb_keymap_new_from_string(context,keys.constData(),XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
    } else if (!map && qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) {
        xkb_rule_names rules{};
        rules.layout="us";
        layout=xkb_keymap_new_from_names(context,&rules,XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    xkb_context_unref(context);
    if (!layout) return {};
    QHash<uint,QList<unsigned>> codes;
    auto* state=xkb_state_new(layout);
    if (state) {
        const auto shift=xkb_keymap_mod_get_index(layout,XKB_MOD_NAME_SHIFT);
        for (int level=0;level<2 && shift<32;++level) {
            xkb_state_update_mask(state,unsigned(level)<<shift,0,lockedMods,0,0,group);
            for (auto key=xkb_keymap_min_keycode(layout);key<=xkb_keymap_max_keycode(layout) && key<256;++key) {
                if (key<8 || (key>=KEY_KP7+8 && key<=KEY_KPDOT+8)) continue;
                auto point=xkb_state_key_get_utf32(state,key);
                if (point && !codes.contains(point)) codes.insert(point,level ? QList<unsigned>{KEY_LEFTSHIFT,key-8} : QList<unsigned>{key-8});
            }
        }
        xkb_state_unref(state);
    }
    xkb_keymap_unref(layout);
    codes.insert('\n',{KEY_ENTER});
    codes.insert('\t',{KEY_TAB});
    for (auto point : QString(text).replace(u"\r\n"_s,u"\n"_s).toUcs4()) {
        if (!codes.contains(point) || (point<32 && point!='\t' && point!='\n')) return {};
        out.push_back(codes.value(point));
    }
    return out;
}

bool RemoteInput::send(const QList<unsigned>& keys)
{
    if (!sender || pointer || keys.isEmpty()) return false;
    dispatch();
    if (!device || !sender || locked) return false;
    const auto stamp=generation;
    ei_device_start_emulating(device, ++sequence);
    auto key = [this](unsigned key, bool down) {
        ei_device_keyboard_key(device, key, down);
        ei_device_frame(device,ei_now(sender));
    };
    for (auto code:keys) key(code,true);
    for (auto it=keys.crbegin();it!=keys.crend();++it) key(*it,false);
    ei_device_stop_emulating(device);
    dispatch();
    return stamp==generation && device && !locked;
}

bool RemoteInput::move(int x,int y)
{
    if (!sender || !pointer || locked || pressed) return false;
    dispatch();
    if (!device) return false;
    ei_device_start_emulating(device,++sequence);
    ei_device_pointer_motion(device,x,y);
    ei_device_frame(device,ei_now(sender));
    ei_device_stop_emulating(device);
    return true;
}

bool RemoteInput::click(int key,bool down,int ticks)
{
    if (!sender || !pointer || (locked && down)) return false;
    dispatch();
    auto d=ticks?scroll:buttons;
    if (!d) return false;
    if (ticks) {
        ei_device_start_emulating(d,++sequence);
        ei_device_scroll_discrete(d,0,-120*ticks);
    } else {
        if (down) {
            if (pressed) return false;
            pressed=key;
            ei_device_start_emulating(d,++sequence);
        } else {
            if (int(pressed)!=key) return false;
            pressed=0;
        }
        ei_device_button_button(d,key,down);
    }
    ei_device_frame(d,ei_now(sender));
    if (ticks || !down) ei_device_stop_emulating(d);
    return true;
}

void RemoteInput::reset(bool keepSession)
{
    ++generation;
    group=lockedMods=0;
    if (buttons && pressed && sender) {
        ei_device_button_button(buttons,pressed,false);
        ei_device_frame(buttons,ei_now(sender));
        ei_device_stop_emulating(buttons);
    }
    pressed=0;
    if (buttons) buttons=ei_device_unref(buttons);
    if (scroll) scroll=ei_device_unref(scroll);
    timeout.stop();
    if (!path.isEmpty()) {
        bus.disconnect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)));
        bus.send(QDBusMessage::createMethodCall(service,path,request,u"Close"_s));
        path.clear();
    }
    if (!session.isEmpty() && !keepSession) {
        bus.disconnect(service,session,sessionInterface,u"Closed"_s,this,SLOT(closed()));
        bus.send(QDBusMessage::createMethodCall(service,session,sessionInterface,u"Close"_s));
        session.clear();
    }
    if (notifier) { notifier->setEnabled(false); notifier->deleteLater(); notifier = nullptr; }
    if (device) device = ei_device_unref(device);
    if (sender) sender = ei_unref(sender);
}

void RemoteInput::failed(const char* stage,bool transient)
{
    qWarning("RemoteDesktop input unavailable at %s", stage);
    const bool again=transient && retries<2 && safeFile(tokenPath) && QFileInfo::exists(tokenPath);
    // 撤销时 libei 的断线可能比门户 Closed 先到，重连前继续接收撤销通知。
    reset(again);
    reconnect=again;
    if (!transient && safeFile(tokenPath)) QFile::remove(tokenPath);
    message=problemText(again);
    emit changed();
    emit failure(QString::fromLatin1(stage),message,again);
    if (again) {
        ++retries;
        QTimer::singleShot(350*retries,this,[this,stamp=generation] {
            if (stamp==generation && reconnect && !locked) start(true);
        });
    }
}

void RemoteInput::ask(QString step, QVariantMap options)
{
    method = step;
    const auto id = handle();
    options.insert(u"handle_token"_s,id);
    path = portal + u"/request/"_s + bus.baseService().mid(1).replace(u'.',u'_') + u'/' + id;
    if (!bus.connect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)))) {
        failed("subscribe");
        return;
    }
    auto call = QDBusMessage::createMethodCall(service,portal,remote,step);
    if (!session.isEmpty()) call << QVariant::fromValue(QDBusObjectPath(session));
    if (step == u"Start") call << QString();
    call << options;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,expected=path] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (path == expected && (reply.isError() || reply.value().path() != expected))
            failed(qPrintable(method));
    });
}

void RemoteInput::connectEis()
{
    auto call = QDBusMessage::createMethodCall(service,portal,remote,u"ConnectToEIS"_s);
    call << QVariant::fromValue(QDBusObjectPath(session)) << QVariantMap{};
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call),this);
    connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,epoch=generation] {
        QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
        watcher->deleteLater();
        if (epoch != generation) return;
        if (reply.isError() || !reply.value().isValid()) {
            const auto type=reply.error().type();
            failed("ConnectToEIS",type==QDBusError::Disconnected || type==QDBusError::NoReply
                || type==QDBusError::Timeout || type==QDBusError::TimedOut);
            return;
        }
        sender = ei_new_sender(nullptr);
        ei_configure_name(sender,pointer ? "LinuxShun pointer" : "LinuxShun keyboard");
        if (ei_setup_backend_fd(sender,reply.value().takeFileDescriptor()) != 0) { failed("EIS fd",true); return; }
        notifier = new QSocketNotifier(ei_get_fd(sender),QSocketNotifier::Read,this);
        connect(notifier,&QSocketNotifier::activated,this,[this,epoch] { if (epoch == generation) dispatch(); });
        dispatch();
    });
}

void RemoteInput::dispatch()
{
    ei_dispatch(sender);
    while (auto* event = ei_get_event(sender)) {
        switch (ei_event_get_type(event)) {
        case EI_EVENT_KEYBOARD_MODIFIERS:
            group=ei_event_keyboard_get_xkb_group(event);
            lockedMods=ei_event_keyboard_get_xkb_mods_locked(event);
            break;
        case EI_EVENT_SEAT_ADDED:
            if (pointer) ei_seat_bind_capabilities(ei_event_get_seat(event),EI_DEVICE_CAP_POINTER,
                EI_DEVICE_CAP_BUTTON,EI_DEVICE_CAP_SCROLL,nullptr);
            else ei_seat_bind_capabilities(ei_event_get_seat(event),EI_DEVICE_CAP_KEYBOARD,nullptr);
            break;
        case EI_EVENT_DEVICE_RESUMED: {
            auto* keyboard = ei_event_get_device(event);
            if (pointer && !buttons && ei_device_has_capability(keyboard,EI_DEVICE_CAP_BUTTON)) buttons=ei_device_ref(keyboard);
            if (pointer && !scroll && ei_device_has_capability(keyboard,EI_DEVICE_CAP_SCROLL)) scroll=ei_device_ref(keyboard);
            if (!device && ei_device_has_capability(keyboard,pointer?EI_DEVICE_CAP_POINTER:EI_DEVICE_CAP_KEYBOARD)) {
                device = ei_device_ref(keyboard);
                timeout.stop();
                QTimer::singleShot(10000,this,[this,stamp=generation] {
                    if (stamp==generation && device) retries=0;
                });
                emit changed();
            }
            break;
        }
        case EI_EVENT_DEVICE_REMOVED:
        case EI_EVENT_DEVICE_PAUSED:
            if (buttons && ei_event_get_device(event)==buttons) {buttons=ei_device_unref(buttons);pressed=0;}
            if (scroll && ei_event_get_device(event)==scroll) scroll=ei_device_unref(scroll);
            if (device && ei_event_get_device(event) == device) {
                device = ei_device_unref(device);
                emit changed();
                QTimer::singleShot(450,this,[this,stamp=generation] {
                    if (generation==stamp && !device) failed("keyboard paused",true);
                });
            }
            break;
        case EI_EVENT_DISCONNECT:
            ei_event_unref(event);
            failed("EIS disconnect",true);
            return;
        default: break;
        }
        ei_event_unref(event);
    }
}

void RemoteInput::lockChanged(bool on)
{
    locked=on;
    emit changed();
    if (!on && reconnect) start(true);
}

void RemoteInput::closed() { if (!session.isEmpty()) failed("session closed"); }
void RemoteInput::response(uint status, const QVariantMap& values)
{
    bus.disconnect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)));
    path.clear();
    if (status) { failed(qPrintable(method)); return; }
    if (method == u"CreateSession") {
        session = values.value(u"session_handle"_s).toString();
        if (!session.startsWith(portal + u"/session/"_s)) { session.clear(); failed("session handle"); return; }
        bus.connect(service,session,sessionInterface,u"Closed"_s,this,SLOT(closed()));
        QVariantMap opts{{u"types"_s,pointer?2u:1u},{u"persist_mode"_s,2u}};
        QFile token(tokenPath);
        if (safeFile(tokenPath) && token.open(QIODevice::ReadOnly) && token.size() <= 4096)
            opts.insert(u"restore_token"_s,QString::fromUtf8(token.readAll()));
        ask(u"SelectDevices"_s,opts);
    } else if (method == u"SelectDevices") ask(u"Start"_s,{});
    else {
        if (!(values.value(u"devices"_s).toUInt() & (pointer?2u:1u))) { failed("keyboard denied"); return; }
        const auto bytes = values.value(u"restore_token"_s).toString().toUtf8();
        if (!bytes.isEmpty() && bytes.size() <= 4096) {
            QSaveFile token(tokenPath);
            if (!safeFile(tokenPath) || !token.open(QIODevice::WriteOnly)
                || !token.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
                || token.write(bytes) != bytes.size() || !token.commit()) {
                message = tr("授权仅在本次运行有效，无法保存凭据。");
                qWarning("Cannot persist keyboard restore token");
            }
        } else if (safeFile(tokenPath)) QFile::remove(tokenPath);
        connectEis();
    }
}
}
