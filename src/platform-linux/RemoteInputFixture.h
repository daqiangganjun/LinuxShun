#pragma once
#include <libeis.h>
#include <functional>
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QVariantMap>
#include <linux/input-event-codes.h>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QDBusConnection>
#include <QSocketNotifier>
#include <QTimer>

using namespace Qt::StringLiterals;
inline const auto portalPath=u"/org/freedesktop/portal/desktop"_s;
class Portal final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.freedesktop.portal.RemoteDesktop")
public:
    eis* server = eis_new(nullptr);
    QStringList sent;
    uint type=1;
    QList<int> buttons,wheels;
    std::function<void(int,int)> move;
    eis_client* active=nullptr;
    QString session;
    std::function<void(int,bool)> key;
    int attempts=0;
    bool granted = false;
    bool denyEis = false;
    bool resumed = false;
    bool selected = false;
    int sessions = 0;
    Portal()
    {
        if (eis_setup_backend_fd(server)) qFatal("Cannot set up EIS");
        auto* input = new QSocketNotifier(eis_get_fd(server),QSocketNotifier::Read,this);
        connect(input,&QSocketNotifier::activated,this,[this] {
            eis_dispatch(server);
            while (auto* event = eis_get_event(server)) {
                auto* client = eis_event_get_client(event);
                switch (eis_event_get_type(event)) {
                case EIS_EVENT_CLIENT_CONNECT: {
                    active=client;
                    eis_client_connect(client);
                    auto* seat = eis_client_new_seat(client,"test");
                    if (type&1) eis_seat_configure_capability(seat,EIS_DEVICE_CAP_KEYBOARD);
                    if (type&2) for (auto cap:{EIS_DEVICE_CAP_POINTER,EIS_DEVICE_CAP_BUTTON,EIS_DEVICE_CAP_SCROLL})
                        eis_seat_configure_capability(seat,cap);
                    eis_seat_add(seat);
                    eis_seat_unref(seat);
                    break;
                }
                case EIS_EVENT_SEAT_BIND: {
                    // 键盘和指针各是一个设备，和真实合成器一样。
                    const auto add=[event](std::initializer_list<eis_device_capability> caps) {
                        if (!eis_event_seat_has_capability(event,*caps.begin())) return;
                        auto* device = eis_seat_new_device(eis_event_get_seat(event));
                        eis_device_configure_name(device,"test");
                        for (auto cap:caps) eis_device_configure_capability(device,cap);
                        eis_device_add(device);
                        eis_device_resume(device);
                        eis_device_unref(device);
                    };
                    if (type&1) add({EIS_DEVICE_CAP_KEYBOARD});
                    if (type&2) add({EIS_DEVICE_CAP_POINTER,EIS_DEVICE_CAP_BUTTON,EIS_DEVICE_CAP_SCROLL});
                    break;
                }
                case EIS_EVENT_CLIENT_DISCONNECT:
                    if (client==active) active=nullptr;
                    break;
                case EIS_EVENT_POINTER_MOTION:
                    if (move) move(qRound(eis_event_pointer_get_dx(event)),qRound(eis_event_pointer_get_dy(event)));
                    break;
                case EIS_EVENT_BUTTON_BUTTON:
                    buttons.append(int(eis_event_button_get_button(event))*(eis_event_button_get_is_press(event)?1:-1));
                    break;
                case EIS_EVENT_SCROLL_DISCRETE:
                    wheels.append(eis_event_scroll_get_discrete_dy(event));
                    break;
                case EIS_EVENT_KEYBOARD_KEY:
                    if (key) key(eis_event_keyboard_get_key(event),eis_event_keyboard_get_key_is_press(event));
                    sent.append(QString::number(int(eis_event_keyboard_get_key(event)) * (eis_event_keyboard_get_key_is_press(event) ? 1 : -1)));
                    break;
                default: break;
                }
                eis_event_unref(event);
            }
        });
    }
    ~Portal() override { eis_unref(server); }
    QDBusObjectPath reply(const QVariantMap& options, uint status, QVariantMap data)
    {
        auto sender = message().service().mid(1).replace(u'.',u'_');
        const auto handle = portalPath + u"/request/"_s + sender + u'/' + options.value(u"handle_token"_s).toString();
        QTimer::singleShot(10,this,[handle,status,data] {
            auto signal = QDBusMessage::createSignal(handle,u"org.freedesktop.portal.Request"_s,u"Response"_s);
            signal << status << data;
            QDBusConnection::sessionBus().send(signal);
        });
        return QDBusObjectPath(handle);
    }
public slots:
    QDBusObjectPath CreateSession(const QVariantMap& opts)
    {
        ++attempts;
        session=portalPath + u"/session/clip/"_s + opts.value(u"session_handle_token"_s).toString();
        return reply(opts,0,{{u"session_handle"_s,session}});
    }
    QDBusObjectPath SelectDevices(const QDBusObjectPath&,const QVariantMap& opts)
    {
        selected = opts.value(u"types"_s).toUInt() == type && opts.value(u"persist_mode"_s).toUInt() == 2;
        resumed = opts.value(u"restore_token"_s).toString() == u"synthetic-%1"_s.arg(sessions);
        return reply(opts,selected ? 0u : 2u,{});
    }
    QDBusObjectPath Start(const QDBusObjectPath&,const QString&,const QVariantMap& opts)
    {
        if (!granted && !resumed) return reply(opts,1,{});
        return reply(opts,0,{{u"devices"_s,type},{u"restore_token"_s,u"synthetic-%1"_s.arg(++sessions)}});
    }
    QDBusUnixFileDescriptor ConnectToEIS(const QDBusObjectPath&,const QVariantMap&)
    {
        if (denyEis) {
            sendErrorReply(u"org.freedesktop.portal.Error.NotAllowed"_s,u"Keyboard access denied"_s);
            return {};
        }
        QDBusUnixFileDescriptor fd;
        fd.giveFileDescriptor(eis_backend_fd_add_client(server));
        return fd;
    }
};
