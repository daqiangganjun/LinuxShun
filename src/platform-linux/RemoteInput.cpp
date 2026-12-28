#include "RemoteInput.h"
#include "desktop/Select.h"
#include "desktop/portal/RemoteDesktop.h"
#include "desktop/Session.h"
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QDBusPendingCallWatcher>
#include <QDBusUnixFileDescriptor>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QUuid>
#include <libei.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
const QString service = u"org.freedesktop.portal.Desktop"_s;
const QString portalPath = u"/org/freedesktop/portal/desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
}
RemoteInput::RemoteInput(QObject* parent,QString path,Capability capability,std::function<QString(bool)> problem)
    : InputInjector(parent),tokenPath(std::move(path)),keys(unsigned(capability)&1),pointer(unsigned(capability)&2),
      capability(capability),problemText(std::move(problem))
{
    connect(this,&RemoteInput::failure,this,&desktop::InputInjector::failed);
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] { failed("timeout"); });
    auto& desktopSession=desktop::get<desktop::Session>();
    locked=desktopSession.locked();
    connect(&desktopSession,&desktop::Session::lockedChanged,this,&RemoteInput::lockChanged);
}

RemoteInput::~RemoteInput() { reset(); }
desktop::Support RemoteInput::support() const
{
    using desktop::State;
    if (available()) return {State::Ready,"ok",{}};
    static const bool portalPresent=[] {
        auto call=QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s,u"/org/freedesktop/DBus"_s,
            u"org.freedesktop.DBus"_s,u"NameHasOwner"_s);
        call << service;
        const auto bus=QDBusConnection::sessionBus();
        if (bus.call(call,QDBus::Block,60).arguments().value(0).toBool()) return true;
        call=QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s,u"/org/freedesktop/DBus"_s,
            u"org.freedesktop.DBus"_s,u"ListActivatableNames"_s);
        return bus.call(call,QDBus::Block,40).arguments().value(0).toStringList().contains(service);
    }();
    if (!portalPresent) return {State::Unsupported,"no-portal",u"没有找到远程控制门户，无法模拟按键。"_s};
    if (!message.isEmpty()) return {State::Failed,"input-failed",message};
    return {State::NeedsConsent,"consent",u"需要在系统对话框中授权模拟输入。"_s};
}
bool RemoteInput::available() const { return (!keys || device) && (!pointer || motion); }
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
        if (QFile::exists(tokenPath) && (!portal::safeToken(tokenPath) || !QFile::remove(tokenPath)))
            message = tr("未能清除输入授权记录，请检查数据目录权限。");
        emit changed();
        return;
    }
    timeout.start(60000);
    emit changed();
    grant=new portal::RemoteDesktop(this,service,tokenPath,portal::RemoteDesktop::Device(capability));
    connect(grant,&portal::RemoteDesktop::failed,this,[this](const QString& stage){failed(qPrintable(stage));});
    connect(grant,&portal::RemoteDesktop::closed,this,[this]{failed("session closed");});
    connect(grant,&portal::RemoteDesktop::granted,this,[this](bool saved){
        emit granted(saved);
        if (!saved) {
            message = tr("授权仅在本次运行有效，无法保存凭据。");
            qWarning("Cannot persist keyboard restore token");
        }
        connectEis();
    });
    grant->start();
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
    if (!device || locked) return out;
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
    if (!sender || !device || keys.isEmpty()) return false;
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
    if (!sender || !motion || locked || pressed) return false;
    dispatch();
    if (!motion) return false;
    ei_device_start_emulating(motion,++sequence);
    ei_device_pointer_motion(motion,x,y);
    ei_device_frame(motion,ei_now(sender));
    ei_device_stop_emulating(motion);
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

bool RemoteInput::scrollSideways(int ticks)
{
    if (!sender || !pointer || locked || !ticks) return false;
    dispatch();
    if (!scroll) return false;
    ei_device_start_emulating(scroll,++sequence);
    ei_device_scroll_discrete(scroll,120*ticks,0);
    ei_device_frame(scroll,ei_now(sender));
    ei_device_stop_emulating(scroll);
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
    // keepSession：放弃请求，但会话留着接收撤销通知。撤销授权对象可能正在发信号，延后销毁。
    if (grant && keepSession) grant->cancelRequest();
    else if (grant) {
        grant->disconnect(this);
        grant->close();
        grant->deleteLater();
        grant=nullptr;
    }
    if (notifier) { notifier->setEnabled(false); notifier->deleteLater(); notifier = nullptr; }
    if (device) device = ei_device_unref(device);
    if (motion) motion = ei_device_unref(motion);
    if (sender) sender = ei_unref(sender);
}

void RemoteInput::failed(const char* stage,bool transient)
{
    qWarning("RemoteDesktop input unavailable at %s", stage);
    const bool again=transient && retries<2 && portal::safeToken(tokenPath) && QFileInfo::exists(tokenPath);
    // 撤销时 libei 的断线可能比门户 Closed 先到，重连前继续接收撤销通知。
    reset(again);
    reconnect=again;
    if (!transient) portal::forgetToken(tokenPath);
    message=problemText(again);
    emit changed();
    emit supportChanged();
    emit failure(QString::fromLatin1(stage),message,again);
    if (again) {
        ++retries;
        QTimer::singleShot(350*retries,this,[this,stamp=generation] {
            if (stamp==generation && reconnect && !locked) start(true);
        });
    }
}

void RemoteInput::connectEis()
{
    if (!grant) return;
    auto call = QDBusMessage::createMethodCall(service,portalPath,remote,u"ConnectToEIS"_s);
    call << QVariant::fromValue(QDBusObjectPath(grant->session())) << QVariantMap{};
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
        ei_configure_name(sender,keys ? pointer ? "LinuxShun input" : "LinuxShun keyboard" : "LinuxShun pointer");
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
            if (keys) ei_seat_bind_capabilities(ei_event_get_seat(event),EI_DEVICE_CAP_KEYBOARD,nullptr);
            break;
        case EI_EVENT_DEVICE_RESUMED: {
            auto* added = ei_event_get_device(event);
            const bool before=available();
            if (pointer && !buttons && ei_device_has_capability(added,EI_DEVICE_CAP_BUTTON)) buttons=ei_device_ref(added);
            if (pointer && !scroll && ei_device_has_capability(added,EI_DEVICE_CAP_SCROLL)) scroll=ei_device_ref(added);
            if (pointer && !motion && ei_device_has_capability(added,EI_DEVICE_CAP_POINTER)) motion=ei_device_ref(added);
            if (keys && !device && ei_device_has_capability(added,EI_DEVICE_CAP_KEYBOARD)) device=ei_device_ref(added);
            if (!before && available()) {
                timeout.stop();
                QTimer::singleShot(10000,this,[this,stamp=generation] {
                    if (stamp==generation && available()) retries=0;
                });
                emit changed();
                emit supportChanged();
            }
            break;
        }
        case EI_EVENT_DEVICE_REMOVED:
        case EI_EVENT_DEVICE_PAUSED:
        {
            auto* gone=ei_event_get_device(event);
            const bool before=available();
            if (buttons==gone) {buttons=ei_device_unref(buttons);pressed=0;}
            if (scroll==gone) scroll=ei_device_unref(scroll);
            if (motion==gone) motion=ei_device_unref(motion);
            if (device==gone) device = ei_device_unref(device);
            if (before && !available()) {
                emit changed();
                QTimer::singleShot(450,this,[this,stamp=generation] {
                    if (generation==stamp && !available()) failed("keyboard paused",true);
                });
            }
            break;
        }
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
}

namespace ws::desktop {
using namespace Qt::StringLiterals;
std::unique_ptr<InputInjector> makePortalInput()
{
    // 主程序把 --profile 的数据目录放进属性，凭据跟着配置走。
    auto folder=qApp?qApp->property("inputTokenFolder").toString():QString();
    if (folder.isEmpty()) folder=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return std::make_unique<ws::RemoteInput>(nullptr,folder+u"/input-token"_s,ws::RemoteInput::Capability::Both,
        [](bool again) { return again?u"模拟键鼠的连接中断，正在重连。"_s:u"模拟键鼠没有拿到授权。请重新授权，在系统的“远程控制”窗口里点允许。"_s; });
}
}
