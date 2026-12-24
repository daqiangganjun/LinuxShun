#include "../../capture/Desktop.h"
#include <QApplication>
#include <QAction>
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPlainTextEdit>
#include <QKeyEvent>
#include <linux/input-event-codes.h>
#include <QMimeData>
#include <QSocketNotifier>
#include <QThread>
#include <QTimer>
#include <KGlobalAccel>
#include <libeis.h>
#include "capture/control.h"
#include <unistd.h>
#include <signal.h>

using namespace Qt::StringLiterals;
namespace {
const auto path = u"/org/freedesktop/portal/desktop"_s;
const auto name = u"org.freedesktop.portal.Desktop"_s;
class Delayed final : public QObject {
    wl_display* display = wl_display_connect(nullptr);
    wl_seat* seat = nullptr;
    ext_data_control_manager_v1* manager = nullptr;
    ext_data_control_device_v1* device = nullptr;
    bool exitEarly = false;
public:
    Delayed()
    {
        auto* registry = wl_display_get_registry(display);
        static const wl_registry_listener globals {
            [](void* ptr, wl_registry* r, uint32_t id, const char* name, uint32_t) {
                auto* self = static_cast<Delayed*>(ptr);
                if (!strcmp(name, wl_seat_interface.name))
                    self->seat = static_cast<wl_seat*>(wl_registry_bind(r,id,&wl_seat_interface,1));
                if (!strcmp(name, ext_data_control_manager_v1_interface.name))
                    self->manager = static_cast<ext_data_control_manager_v1*>(wl_registry_bind(r,id,&ext_data_control_manager_v1_interface,1));
            }, [](void*,wl_registry*,uint32_t) {}};
        wl_registry_add_listener(registry,&globals,this);
        if (wl_display_roundtrip(display) < 0 || !seat || !manager) qFatal("Missing test data control");
        wl_registry_destroy(registry);
        device = ext_data_control_manager_v1_get_data_device(manager,seat);
        static const ext_data_control_device_v1_listener listener {
            [](void*,auto*,ext_data_control_offer_v1* o) { ext_data_control_offer_v1_destroy(o); },
            [](void*,auto*,auto*) {}, [](void*,auto*) {}, [](void*,auto*,auto*) {}};
        ext_data_control_device_v1_add_listener(device,&listener,this);
        auto* notifier = new QSocketNotifier(wl_display_get_fd(display),QSocketNotifier::Read,this);
        connect(notifier,&QSocketNotifier::activated,this,[this]{ wl_display_dispatch(display); wl_display_flush(display); });
    }
    ~Delayed() override { wl_display_disconnect(display); }
    void publish(const QByteArray& data,const QByteArray& marker={})
    {
        auto* source=ext_data_control_manager_v1_create_data_source(manager);
        static const ext_data_control_source_v1_listener operations {
            [](void* ptr,auto*,const char* type,int fd) {
                const auto& bytes=*static_cast<QByteArray*>(ptr);
                if (!strcmp(type,"text/plain")) (void)::write(fd,bytes.constData(),bytes.size());
                else (void)::write(fd,"1",1);
                ::close(fd);
            },
            [](void* ptr,ext_data_control_source_v1* src) {
                delete static_cast<QByteArray*>(ptr);
                ext_data_control_source_v1_destroy(src);
            }};
        ext_data_control_source_v1_add_listener(source,&operations,new QByteArray(data));
        ext_data_control_source_v1_offer(source,"text/plain");
        if (!marker.isEmpty()) ext_data_control_source_v1_offer(source,marker.constData());
        ext_data_control_device_v1_set_selection(device,source);
        wl_display_flush(display);
    }
    void offer(bool crash)
    {
        exitEarly = crash;
        auto* source = ext_data_control_manager_v1_create_data_source(manager);
        static const ext_data_control_source_v1_listener listener {
            [](void* ptr,auto*,const char*,int fd) {
                if (static_cast<Delayed*>(ptr)->exitEarly) {
                    (void)::write(fd,"partial",7);
                    ::_exit(0);
                }
                QTimer::singleShot(2500,[fd]{ ::close(fd); });
            },
            [](void*,ext_data_control_source_v1* src) { ext_data_control_source_v1_destroy(src); }};
        ext_data_control_source_v1_add_listener(source,&listener,this);
        ext_data_control_source_v1_offer(source,"text/plain");
        ext_data_control_device_v1_set_selection(device,source);
        wl_display_flush(display);
    }
};

class Portal final : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.freedesktop.portal.RemoteDesktop")
public:
    eis* server = eis_new(nullptr);
    QStringList sent;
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
                    eis_seat_configure_capability(seat,EIS_DEVICE_CAP_KEYBOARD);
                    eis_seat_add(seat);
                    eis_seat_unref(seat);
                    break;
                }
                case EIS_EVENT_SEAT_BIND: {
                    if (!eis_event_seat_has_capability(event,EIS_DEVICE_CAP_KEYBOARD)) break;
                    auto* device = eis_seat_new_device(eis_event_get_seat(event));
                    eis_device_configure_name(device,"clipboard");
                    eis_device_configure_capability(device,EIS_DEVICE_CAP_KEYBOARD);
                    eis_device_add(device);
                    eis_device_resume(device);
                    eis_device_unref(device);
                    break;
                }
                case EIS_EVENT_CLIENT_DISCONNECT:
                    if (client==active) active=nullptr;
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
        const auto handle = path + u"/request/"_s + sender + u'/' + options.value(u"handle_token"_s).toString();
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
        session=path + u"/session/clip/"_s + opts.value(u"session_handle_token"_s).toString();
        return reply(opts,0,{{u"session_handle"_s,session}});
    }
    QDBusObjectPath SelectDevices(const QDBusObjectPath&,const QVariantMap& opts)
    {
        selected = opts.value(u"types"_s).toUInt() == 1 && opts.value(u"persist_mode"_s).toUInt() == 2;
        resumed = opts.value(u"restore_token"_s).toString() == u"synthetic-%1"_s.arg(sessions);
        return reply(opts,selected ? 0u : 2u,{});
    }
    QDBusObjectPath Start(const QDBusObjectPath&,const QString&,const QVariantMap& opts)
    {
        if (!granted && !resumed) return reply(opts,1,{});
        return reply(opts,0,{{u"devices"_s,1u},{u"restore_token"_s,u"synthetic-%1"_s.arg(++sessions)}});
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

class Peer : public QLabel {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.linuxshun.Test")
public:
    Portal portal;
    Delayed delayed;
    int dropped = 0;
    QLabel terminal;
    QPlainTextEdit field{this};
    Qt::KeyboardModifiers mods;
    int delay=-1;
    QByteArray lastMarker;
    QString savedText,copyWords;
    void dragEnterEvent(QDragEnterEvent* event) override { if (event->mimeData()->hasUrls()) event->acceptProposedAction(); }
    void dropEvent(QDropEvent* event) override
    {
        dropped = event->mimeData()->urls().size();
        event->acceptProposedAction();
        setText(u"Files received: %1"_s.arg(dropped));
    }
    QAction klipper;
    Peer()
    {
        setWindowTitle(u"Clipboard integration test"_s);
        setMinimumSize(720,400);
        field.setGeometry(30,260,640,100);
        portal.key=[this](int code,bool down) {
            if (code==KEY_LEFTCTRL) mods.setFlag(Qt::ControlModifier,down);
            if (code==KEY_LEFTSHIFT) mods.setFlag(Qt::ShiftModifier,down);
            if (code==KEY_C && down && mods==Qt::ControlModifier && isActiveWindow() && !copyWords.isEmpty())
                qApp->clipboard()->setText(copyWords);
            if (delay<0 || (code!=KEY_V && code!=KEY_INSERT) || !down || !isActiveWindow()) return;
            QTimer::singleShot(delay,this,[this,code,held=mods] {
                if (!isActiveWindow() || !field.hasFocus()) return;
                for (auto type : {QEvent::KeyPress,QEvent::KeyRelease}) {
                    QKeyEvent event(type,code==KEY_V ? Qt::Key_V : Qt::Key_Insert,held);
                    QApplication::sendEvent(&field,&event);
                }
            });
        };
        setAcceptDrops(true);
        setAlignment(Qt::AlignCenter);
        show();
        klipper.setText(u"Clipboard test"_s);
        klipper.setObjectName(u"show-on-mouse-pos"_s);
        klipper.setProperty("componentName",u"plasmashell"_s);
        klipper.setProperty("componentDisplayName",u"Plasma"_s);
        if (!KGlobalAccel::self()->setShortcut(&klipper,{QKeySequence(Qt::META|Qt::Key_V),QKeySequence(Qt::META|Qt::Key_F8)},KGlobalAccel::NoAutoloading))
            qFatal("Cannot register fixture shortcut");
    }
public slots:
    QString action(const QString& op)
    {
        auto* cb = qApp->clipboard();
        if (op == u"plasma-stop") {
            KGlobalAccel::self()->removeAllShortcuts(&klipper);
            QDBusConnection::sessionBus().unregisterService(u"org.kde.plasmashell"_s);
            return u"ok"_s;
        }
        if (op == u"plasma-start") {
            if (!KGlobalAccel::self()->setShortcut(&klipper,{QKeySequence(Qt::META|Qt::Key_V),QKeySequence(Qt::META|Qt::Key_F8)},KGlobalAccel::NoAutoloading)) return {};
            QDBusConnection::sessionBus().registerService(u"org.kde.plasmashell"_s);
            return u"ok"_s;
        }
        if (op == u"deny-eis") { portal.granted=true; portal.denyEis=true; return u"ok"_s; }
        if (op == u"disconnect" || op == u"disconnect-revoke") {
            if (!portal.active) return u"absent"_s;
            eis_client_disconnect(portal.active);
            eis_dispatch(portal.server);
            if (op == u"disconnect-revoke") QTimer::singleShot(90,this,[this]{action(u"revoke"_s);});
            return u"ok"_s;
        }
        if (op == u"revoke") {
            portal.granted=false;
            return QDBusConnection::sessionBus().send(QDBusMessage::createSignal(portal.session,u"org.freedesktop.portal.Session"_s,u"Closed"_s)) ? u"ok"_s : u"error"_s;
        }
        if (op == u"attempts") return QString::number(portal.attempts);
        if (op.startsWith(u"consume-")) {
            field.clear();
            field.setFocus();
            delay=op.mid(8).toInt();
            return u"ok"_s;
        }
        if (op == u"primary") { cb->setText(u"selected words"_s,QClipboard::Selection); return u"ok"_s; }
        if (op == u"fallback") {
            cb->clear(QClipboard::Selection);
            copyWords=u"fallback words"_s;
            return u"ok"_s;
        }
        if (op == u"empty-selection") { copyWords.clear(); cb->clear(QClipboard::Selection); return u"ok"_s; }
        if (op == u"password-selection") {
            auto* mime=new QMimeData;
            mime->setText(u"masked"_s);
            mime->setData(u"application/x-kde-passwordManagerHint"_s,"secret");
            cb->setMimeData(mime,QClipboard::Selection);
            return u"ok"_s;
        }
        if (op == u"rich-copy") {
            auto* mime=new QMimeData;
            mime->setText(u"original"_s);
            mime->setData(u"application/x-test-rich"_s,"extra");
            cb->setMimeData(mime);
            return u"ok"_s;
        }
        if (op == u"rich-match") return cb->text()==u"original" && cb->mimeData()->data(u"application/x-test-rich"_s)=="extra" ? u"ok"_s : u"no"_s;
        if (op == u"inserted") return field.toPlainText();
        if (op == u"fullscreen") { showFullScreen(); return u"ok"_s; }
        if (op == u"normal") { showNormal(); return u"ok"_s; }
        if (op == u"remember") {
            savedText=cb->text();
            for (const auto& type : cb->mimeData()->formats()) if (type.startsWith(u"application/x-linuxshun-")) {
                auto marker=type.toLatin1();
                if (lastMarker==marker) return u"repeated"_s;
                lastMarker=marker;
                return u"ok"_s;
            }
            return u"absent"_s;
        }
        if (op == u"replay" || op == u"stripped") {
            delayed.publish(savedText.toUtf8(),op==u"replay" ? lastMarker : QByteArray());
            return u"ok"_s;
        }
        if (op == u"sentinel") {delayed.publish("sentinel"); return u"ok"_s;}
        if (op == u"grant") { portal.granted = true; return u"ok"_s; }
        if (op == u"restore") return portal.resumed ? u"ok"_s : u"no"_s;
        if (op == u"keys") return portal.sent.join(u',');
        if (op == u"clear") { portal.sent.clear(); return u"ok"_s; }
        if (op == u"dropped") return QString::number(dropped);
        if (op == u"terminal") {
            QGuiApplication::setDesktopFileName(u"org.kde.konsole"_s);
            terminal.setText(u"Terminal shortcut test"_s);
            terminal.resize(680,480);
            terminal.show();
            return u"ok"_s;
        }
        if (op == u"source") {
            terminal.hide();
            QGuiApplication::setDesktopFileName(u"org.linuxshun.source"_s);
            return u"ok"_s;
        }
        if (op == u"focused") return (isActiveWindow() || terminal.isActiveWindow()) ? u"yes"_s : u"no"_s;
        if (op == u"read") return cb->text();
        if (op == u"custom") return cb->mimeData()->data(u"chromium/x-web-custom-data"_s)=="web-extra" ? u"yes"_s : u"no"_s;
        if (op == u"rich") return cb->mimeData()->hasHtml() ? u"yes"_s : u"no"_s;
        if (op == u"received-image") {
            const auto image = cb->image();
            if (image.isNull() || !image.save(qEnvironmentVariable("WORK")+u"/received.png"_s)) return {};
            return QString::number(image.width()) + u"x"_s + QString::number(image.height());
        }
        if (op == u"pixels") return cb->image().size() == QSize(1500,1200) ? u"yes"_s : u"no"_s;
        if (op == u"uris") return QString::number(cb->mimeData()->urls().size());
        if (op == u"exported") {
            QFile file(cb->mimeData()->urls().value(0).toLocalFile());
            if (!file.open(QIODevice::ReadOnly)) return {};
            return QString::fromUtf8(file.readAll());
        }
        if (op.startsWith(u"shot-")) {
            QString error;
            auto outputs = ws::capture::currentOutputs();
            if (!ws::capture::freeze(outputs,false,error) || outputs.empty()
                || !outputs.front().image.save(qEnvironmentVariable("WORK")+u"/screens/"_s+op+u".png"_s)) {
                qWarning() << "Screenshot failure" << error;
                return {};
            }
            return u"ok"_s;
        }
        if (op == u"slow" || op == u"exit") {
            QTimer::singleShot(20,this,[this,op]{ delayed.offer(op == u"exit"); });
            return u"ok"_s;
        }
        setText(u"Clipboard source\n"_s + op);
        auto* data = new QMimeData;
        if (op == u"web-image" || op == u"empty-image" || op == u"uri-image" || op == u"table") {
            QImage image(60 + int(op.size()),40,QImage::Format_ARGB32);
            image.fill(qRgb(int(op.at(0).unicode()),50,70));
            data->setImageData(image);
            if (op == u"web-image") data->setHtml(u"<img src='not-fetched.png'>"_s);
            if (op == u"empty-image") data->setData(u"text/plain"_s,{});
            if (op == u"uri-image") data->setUrls({QUrl::fromLocalFile(qEnvironmentVariable("WORK")+u"/first.txt"_s)});
            if (op == u"table") {
                data->setHtml(u"<table><tr><td>A</td><td>B</td></tr><tr><td>C</td><td>D</td></tr></table>"_s);
                data->setData(u"application/x-openoffice-sylk;windows_formatname=\"Sylk\""_s,"fixture");
            }
        } else if (op == u"oversized-html") {
            data->setText(u"keep these words"_s);
            data->setData(u"text/html"_s,QByteArray(17*1024*1024,'x'));
        } else if (op == u"remote-uri") {
            data->setData(u"text/uri-list"_s,"smb://example.invalid/share/file.txt\r\n");
        } else if (op == u"keepass" || op == u"many") {
            data->setText(op);
            if (op == u"many") for (int n=0;n<520;++n) data->setData(u"application/x-test%1"_s.arg(n),"n");
            data->setData(u"application/x-keepassxc-password"_s,"secret");
        } else if (op == u"html") {
            data->setText(u"Zebra"_s);
            data->setHtml(u"<b>Zebra</b>"_s);
            data->setData(u"chromium/x-web-custom-data"_s,"web-extra");
            data->setData(u"text/rtf"_s,"{\\rtf1 Zebra}");
        } else if (op == u"rtf") {
            data->setData(u"text/rtf"_s,"{\\rtf1\\ansi Zebra}");
        } else if (op == u"files") {
            QList<QUrl> files;
            for (auto file : {u"first.txt"_s,u"示例 2.txt"_s}) {
                QFile f(qEnvironmentVariable("WORK")+u'/'+file);
                if (!f.open(QIODevice::WriteOnly)) return {};
                files.append(QUrl::fromLocalFile(f.fileName()));
            }
            data->setUrls(files);
        } else if (op == u"image") {
            QImage im(1500,1200,QImage::Format_RGB32);
            im.fill(Qt::cyan);
            data->setImageData(im);
        } else if (op == u"huge") data->setText(QString(10*1024*1024,u'x'));
        else {
            data->setText(op);
            if (op == u"secret") data->setData(u"x-kde-passwordManagerHint"_s,"secret");
        }
        cb->setMimeData(data);
        return u"ok"_s;
    }
};
}

int main(int argc, char** argv)
{
    const auto work = qEnvironmentVariable("WORK");
    if (work.isEmpty() || qgetenv("WINSHUN_NESTED") != "1" || qgetenv("WAYLAND_DISPLAY") != "wayland-nested"
        || qEnvironmentVariable("XDG_RUNTIME_DIR") != work + u"/run"_s || qEnvironmentVariable("HOME") != work+u"/home"_s
        || !qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(u"unix:path="_s+work+u"/run/bus"_s)) return 2;
    signal(SIGPIPE,SIG_IGN);
    if (argc==2 && QByteArrayView(argv[1])=="--test-plugin") {
        QFile input;
        if (!input.open(stdin,QIODevice::ReadOnly)) return 3;
        while (true) {
            const auto line=input.readLine();
            if (line.isEmpty()) break;
            auto obj=QJsonDocument::fromJson(line).object();
            if (!obj.contains(u"id"_s)) continue;
            QJsonObject response{{u"jsonrpc"_s,u"2.0"_s},{u"id"_s,obj[u"id"_s]},{u"result"_s,QJsonObject{}}};
            puts(QJsonDocument(response).toJson(QJsonDocument::Compact).constData());
            if (obj[u"method"_s].toString()==u"initialize")
                puts(R"({"jsonrpc":"2.0","method":"winshun/settings/update","params":{"settings":{"model":"background","zhipuKey":"reject"}}})");
            fflush(stdout);
        }
        return 0;
    }
    QApplication app(argc,argv);
    app.setDesktopFileName(u"org.linuxshun.source"_s);
    Peer peer;
    auto bus = QDBusConnection::sessionBus();
    bus.registerService(u"org.kde.plasmashell"_s);
    if (!bus.registerObject(path,&peer.portal,QDBusConnection::ExportAllSlots) || !bus.registerService(name)
        || !bus.registerObject(u"/test"_s,&peer,QDBusConnection::ExportAllSlots) || !bus.registerService(u"org.linuxshun.Test"_s))
        qFatal("Cannot register test portal");
    if (!QFile(work+u"/ready"_s).open(QIODevice::WriteOnly|QIODevice::NewOnly)) qFatal("Cannot publish test readiness");
    return app.exec();
}
#include "Fixture.moc"
