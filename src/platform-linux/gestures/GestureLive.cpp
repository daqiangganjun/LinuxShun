#include "QrEncode.h"
#include <QSettings>
#include "Mouse.h"
#include "NestedInput.h"
#include "TestPortal.h"
#include "Desktop.h"
#include <QApplication>
#include <QPlainTextEdit>
#include <QProcess>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <QClipboard>
#include <QMimeData>
#include <QDBusInterface>
#include <QDBusReply>
#include <QTimer>
#include <QScreen>
#include <QElapsedTimer>
#include <QRasterWindow>
#include <QPainter>
#include <LayerShellQt/Window>
#include <QFile>
#include <QSocketNotifier>
#include <QDir>
#include <QScopeGuard>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>

using namespace Qt::StringLiterals;
using namespace mouse;
using ws::captureplugin::NestedInput;
namespace {
bool wait(auto predicate,int ms=2500)
{
    QDeadlineTimer until(ms);
    while (!predicate()) {
        if (until.hasExpired()) return false;
        QTest::qWait(15);
    }
    return true;
}
const auto root=qEnvironmentVariable("WORK");
bool shot(QString id,bool trail=false)
{
    QTest::qWait(180);
    QString error;
    auto outputs=ws::capture::currentOutputs();
    if (outputs.size()!=2 || !ws::capture::freeze(outputs,false,error)) {
        qWarning()<<error;return false;
    }
    for (size_t i=0;i<outputs.size();++i) {
        auto& o=outputs[i];
        if (i==1 && !qFuzzyCompare(o.scale,1.5)) return false;
        if (!o.image.save(root+u"/screens/"_s+id+QString::number(i)+u".png"_s)) return false;
        if (!trail) continue;
        int blue=0;
        for (int y=0;y<o.image.height();++y) for (int x=0;x<o.image.width();++x) {
            auto pixel=o.image.pixelColor(x,y);
            if (pixel.blue()>125 && pixel.blue()-pixel.red()>80) ++blue;
        }
        qInfo()<<"Trail pixels"<<i<<blue;
        if (blue<120) return false;
        if (i==1) {
            // 提示应只有一个蓝色方向标签。双屏切换时不能保留前一帧。
            int chips=0;
            bool previous=false;
            for (int x=0;x<o.image.width();++x) {
                bool hit=false;
                for (int y=585;y<625;++y) {
                    auto c=o.image.pixelColor(x,y);
                    if (c.blue()-c.red()>100) hit=true;
                }
                if (hit && !previous) ++chips;
                previous=hit;
            }
            if (chips!=1) {qWarning()<<"Gesture hint count"<<chips;return false;}
        }
    }
    return true;
}
}
// 只在隔离会话调用，保留按下或松开的真实时序。
struct Input {
    wl_display* display=nullptr;
    wl_registry* registry=nullptr;
    org_kde_kwin_fake_input* handle=nullptr;
    bool bind()
    {
        if (!NestedInput::isolated()) return false;
        display=wl_display_connect(nullptr);
        if (!display) return false;
        registry=wl_display_get_registry(display);
        static const wl_registry_listener globals{
            [](void* p,wl_registry* r,uint32_t id,const char* name,uint32_t version) {
                if (version>=5 && !strcmp(name,"org_kde_kwin_fake_input"))
                    static_cast<Input*>(p)->handle=static_cast<org_kde_kwin_fake_input*>(
                        wl_registry_bind(r,id,&org_kde_kwin_fake_input_interface,5));
            },[](void*,wl_registry*,uint32_t){}};
        wl_registry_add_listener(registry,&globals,this);
        if (wl_display_roundtrip(display)<0 || !handle) return false;
        org_kde_kwin_fake_input_authenticate(handle,"gesture_live","Private virtual KWin test");
        return wl_display_roundtrip(display)>=0;
    }
    void key(int code,int value)
    {
        org_kde_kwin_fake_input_keyboard_key(handle,code,value);
        wl_display_roundtrip(display);
    }
    void middle(int value)
    {
        org_kde_kwin_fake_input_button(handle,BTN_MIDDLE,value);
        wl_display_roundtrip(display);
    }
    void at(int x,int y)
    {
        org_kde_kwin_fake_input_pointer_motion_absolute(handle,wl_fixed_from_int(x),wl_fixed_from_int(y));
        wl_display_roundtrip(display);
    }
    ~Input()
    {
        if (handle) org_kde_kwin_fake_input_destroy(handle);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
};
int main(int argc,char** argv)
{
    if (!NestedInput::isolated()) return 2;
    QApplication app(argc,argv);
    app.setDesktopFileName(u"org.linuxshun.gesturetest"_s);
    QPlainTextEdit editor;
    QString mode=QString::fromUtf8(argv[1]);
    editor.resize(1160,500);
    editor.setPlainText(u"Gesture test"_s);
    editor.show();
    NestedInput device;
    QProcess plugin;
    QByteArray errors,buffer;
    QStringList notes;
    QObject::connect(&plugin,&QProcess::readyReadStandardError,[&]{errors+=plugin.readAllStandardError();});
#define CHECK(expr) do{if (!(expr)){qWarning()<<"Gesture test failed"<<__LINE__<<#expr<<errors<<notes;return 1;}}while(false)
    CHECK(device.bind() && wait([&]{return editor.isActiveWindow();}));
    Input driver;
    CHECK(driver.bind());
    Portal portal;
    // 截图和压缩 PNG 时仍须及时回答 KWin 设备清单查询。
    QThread deviceThread;
    deviceThread.start();
    Devices devices;
    auto finishDevices=qScopeGuard([&]{
        QDBusConnection::sessionBus().unregisterObject(u"/org/kde/KWin/InputDevice"_s);
        if (devices.thread()==&deviceThread)
            QMetaObject::invokeMethod(&devices,[&]{devices.moveToThread(qApp->thread());},Qt::BlockingQueuedConnection);
        deviceThread.quit();
        deviceThread.wait();
    });
    Power power;
    bool acquired=false,ignoreTranslate=false;
    QJsonObject changes;
    auto bus=QDBusConnection::sessionBus();
    CHECK(bus.registerObject(portalPath,&portal,QDBusConnection::ExportAllSlots)
        && bus.registerService(u"org.freedesktop.portal.Desktop"_s));
    CHECK(bus.registerService(u"org.linuxshun.TestDevices"_s) &&
        bus.registerObject(u"/org/kde/KWin/InputDevice"_s,&devices,
            QDBusConnection::ExportAllProperties|QDBusConnection::ExportAllSignals));
    devices.moveToThread(&deviceThread);
    CHECK(bus.registerService(u"org.linuxshun.TestPower"_s) &&
        bus.registerObject(u"/Power"_s,&power,QDBusConnection::ExportAllSlots));
    portal.granted=true;
    auto output=QFile::encodeName(root+u"/forwarded"_s);
    CHECK(!mkfifo(output,0600));
    int out=open(output,O_RDWR|O_NONBLOCK|O_CLOEXEC);
    CHECK(out>=0);
    QSocketNotifier reader(out,QSocketNotifier::Read);
    QList<input_event> forwarded;
    int grabs=0,frames=0;
    auto collect=[&]{
        input_event events[128];
        auto n=read(out,events,sizeof events);
        for (int i=0;i<int(n/ssize_t(sizeof(input_event)));++i) {
            auto e=events[i];
            if (mode==u"actions" && e.type==EV_KEY && e.code==BTN_MIDDLE) driver.middle(e.value);
            if (e.type!=EV_SYN) forwarded.append(e);
            else if (e.code==SYN_CONFIG) {acquired=e.value;grabs+=acquired;}
            else ++frames;
        }
    };
    QObject::connect(&reader,&QSocketNotifier::activated,collect);
    auto fifo=QFile::encodeName(root+u"/mouse"_s);
    CHECK(!mkfifo(fifo,0600));
    int fd=open(fifo,O_RDWR|O_NONBLOCK|O_CLOEXEC);
    CHECK(fd>=0);
#include "Chain.inc"
    auto writeJson=[&](const QJsonObject& obj){
        plugin.write(QJsonDocument(obj).toJson(QJsonDocument::Compact)+'\n');
    };
    int shutdownId=-1;
    bool acknowledged=false;
    auto rpc=[&](QString method,QJsonObject params={}){
        static int seq=100;
        if (method==u"shutdown") shutdownId=seq+1;
        writeJson({{u"method"_s,method},{u"params"_s,params},{u"id"_s,++seq}});
    };
    QStringList calls;
    QObject::connect(&plugin,&QProcess::readyReadStandardOutput,[&] {
        buffer+=plugin.readAllStandardOutput();
        while (buffer.contains('\n')) {
            int n=buffer.indexOf('\n');
            auto obj=QJsonDocument::fromJson(buffer.first(n)).object();
            buffer.remove(0,n+1);
            if (shutdownId>0 && obj.value(u"id").toInt()==shutdownId && obj.contains(u"result"))
                acknowledged=true;
            auto method=obj.value(u"method").toString();
            auto params=obj.value(u"params").toObject();
            if (method==u"winshun/status") {
                auto text=params.value(u"text").toString();
                if (!text.isEmpty()) notes.append(text);
            }
            if (method==u"winshun/settings/update") {
                auto values=params.value(u"settings").toObject();
                for (const auto& k:values.keys()) changes[k]=values.value(k);
            }
            if (method!=u"winshun/tool") continue;
            calls<<params.value(u"name").toString();
            if (ignoreTranslate && calls.last()==u"translate_text") continue;
            QJsonObject result{{u"state"_s,u"ok"_s},{u"text"_s,u"手势测试"_s}};
            writeJson({{u"id"_s,obj.value(u"id")},{u"result"_s,result}});
        }
    });
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert(u"WS_DATA_DIR"_s,root);
    if (mode==u"overlay") {
        env.insert(u"QT_LOGGING_RULES"_s,u"linuxshun.gestures.fade.debug=true"_s);
        QFile fake(root+u"/tools/pactl"_s);
        CHECK(QDir().mkpath(root+u"/tools"_s) && fake.open(QIODevice::WriteOnly));
        fake.write("#!/bin/sh\necho \"$*\" >>\"$WORK/pactl.log\"\n"
                   "[ \"$1\" = get-sink-volume ] && echo 'Volume: front-left: 26214 /  40% / -23.9 dB'\nexit 0\n");
        fake.close();
        CHECK(fake.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner));
        env.insert(u"PATH"_s,root+u"/tools:"_s+env.value(u"PATH"_s));
    }
    plugin.setProcessEnvironment(env);
    qApp->clipboard()->setText(u"stale text"_s,QClipboard::Selection);
    auto cleanup=qScopeGuard([&]{
        if (plugin.state()!=QProcess::NotRunning) {
            auto previous=errors.size();
            plugin.closeWriteChannel();
            if (!plugin.waitForFinished(1200)) {plugin.kill();plugin.waitForFinished(800);}
            if (errors.size()>previous) qInfo()<<"Pending events"<<errors.mid(previous);
        }
        close(fd);close(out);
    });
    plugin.start(QCoreApplication::applicationDirPath()+u"/gesture_probe"_s,QStringList{u"--plugin"_s});
    CHECK(plugin.waitForStarted());
    QJsonObject settings{{u"mouse"_s,u"fixture"_s},{u"keyboard"_s,true},{u"trail"_s,true},{u"hints"_s,true}};
    auto rule=[&](QString action,QString kind=u"do"_s,QString appName={}) {
        QJsonObject r{{u"on"_s,u"R"_s},{kind,action}};
        if (!appName.isEmpty()) r.insert(u"apps"_s,QJsonArray{appName});
        QJsonArray list{r,QJsonObject{{u"on"_s,u"wheel:up"_s},{u"do"_s,u"volumeup"_s}}};
        if (mode==u"live")
            list.append(QJsonObject{{u"on"_s,u"corner:tl"_s},{u"do"_s,u"screenshot"_s}});
        if (mode==u"power" || mode==u"selection")
            list.append(QJsonObject{{u"on"_s,u"key:Ctrl+Alt+F9"_s},{u"do"_s,u"copy"_s}});
        if (settings.value(u"bar").toBool())
            list.append(QJsonObject{{u"on"_s,u"bar:1"_s},{u"do"_s,u"copy"_s}});
        settings.insert(u"rules"_s,QString::fromUtf8(QJsonDocument(QJsonObject{{u"version"_s,2},{u"rules"_s,list}}).toJson(QJsonDocument::Compact)));
    };
    auto update=[&]{
        const auto before=errors.count("Settings applied");
        rpc(u"settingsChanged"_s,{{u"settings"_s,settings}});
        QTest::qWait(110);
        if (errors.count("Settings applied")==before) qWarning()<<"Settings still pending";
    };
    rule(u"copy"_s);
    auto start=[&] {
        rpc(u"initialize"_s,{{u"settings"_s,settings},{u"dataDir"_s,root},{u"locale"_s,u"zh"_s},{u"appearance"_s,QJsonObject{}}});
    };
    start();
    CHECK(wait([&]{return portal.active && devices.checks>0 && errors.contains("KWin pointer ready");},4000));
    QDBusInterface probe(u"org.linuxshun.GestureProbe"_s,u"/Gestures"_s,u"org.linuxshun.Gestures"_s);
    auto pid=[&]{return QDBusReply<int>(probe.call(u"helperPid"_s)).value();};
    auto helper=pid();
    CHECK(helper>0 && !acquired && !grabs);
    if (mode==u"recovery") {
        CHECK(wait([&]{return notes.join(u' ').contains(u"未能确认");}));
        CHECK(!acquired && !grabs);
    }
    auto ready=[&]{return wait([&]{return acquired && QDBusReply<bool>(probe.call(u"active"_s)).value();});};
    devices.publish(true);
    CHECK(ready());
    auto inputReady=[&](bool pointer){
        const auto before=errors.count("Channel ready");
        return wait([&]{
            if (errors.count("Channel ready")>before) return true;
            probe.call(QDBus::NoBlock,u"checkChannel"_s,pointer);
            return false;
        },450);
    };
    CHECK(inputReady(false));
    auto arrived=[&](int x,int y) {
        return wait([&]{return QDBusReply<bool>(probe.call(u"arrived"_s,x,y)).value();},450);
    };
    auto move=[&](int x,int y){
        driver.at(x,y);
        return arrived(x,y);
    };
    auto put=[&](std::initializer_list<input_event> batch) {
        return write(fd,batch.begin(),batch.size()*sizeof(input_event))==ssize_t(batch.size()*sizeof(input_event));
    };
    constexpr input_event report{{},EV_SYN,SYN_REPORT,0};
    auto key=[](int code,bool on){return input_event{{},EV_KEY,uint16_t(code),int(on)};};
    auto delta=[](int x){return input_event{{},EV_REL,REL_X,x};};
    auto press=[&](int code,bool on){return put({key(code,on),report});};
    auto right=[&](bool on){return press(BTN_RIGHT,on);};
    auto up=key(BTN_RIGHT,false),down=key(BTN_RIGHT,true);
    auto matches=[&](int i,input_event e){
        return i<forwarded.size() && forwarded[i].type==e.type && forwarded[i].code==e.code && forwarded[i].value==e.value;
    };
    auto plain=[&] {
        auto n=forwarded.size();
        return right(true) && wait([&]{return matches(n,down);},230) && right(false) && wait([&]{return matches(n+1,up);},230);
    };
    auto motion=[&](int count,int x,int y) {
        auto n=forwarded.size();
        if (!put({delta(count),report}) || !wait([&]{return forwarded.size()>n && matches(forwarded.size()-1,delta(count));},230)) return false;
        return move(x,y);
    };
    auto draw=[&] {
        if (!move(1070,370) || !right(true)) return false;
        for (int x=1150;x<=1550;x+=80) if (!motion(39,x,370)) return false;
        return true;
    };
    auto quick=[&](int x=650,int y=370) {
        if (!move(x,y)) return false;
        const auto n=forwarded.size();
        if (!put({down,report,delta(18),delta(9),up,report})) return false;
        // 模拟 uinput 交给 KWin。读到本帧的位移就提交，不额外调度一次 GUI 和睡眠。
        QDeadlineTimer deadline(90);
        while (!deadline.hasExpired()) {
            pollfd channel{out,POLLIN,0};
            if (poll(&channel,1,int(deadline.remainingTime()))<1) return false;
            collect();
            auto first=n+int(matches(n,down));
            if (matches(first,delta(18)) && matches(first+1,delta(9))) return move(x+160,y);
        }
        return false;
    };
#include "OverlayTest.inc"
    auto select=[&](QString text) {
        if (!move(380,405) || !wait([&]{
            return editor.isActiveWindow() && QDBusReply<bool>(probe.call(u"focusedAt"_s,380,405)).value();
        },450)) return false;
        const auto presses=errors.count("left true target/active");
        if (!press(BTN_LEFT,true) || !wait([&]{return errors.count("left true target/active")>presses;},230)) return false;
        if (!motion(110,560,405)) return false;
        int changes=errors.count("primary change");
        qApp->clipboard()->setText(text,QClipboard::Selection);
        if (!wait([&]{return errors.count("primary change")>changes;},230)) return false;
        auto n=forwarded.size();
        return press(BTN_LEFT,false) && wait([&]{return matches(n,key(BTN_LEFT,false));},230);
    };
    auto name=u"linuxshun-gestures-%1"_s.arg(plugin.processId());
    QDBusInterface scripts(u"org.kde.KWin"_s,u"/Scripting"_s,u"org.kde.kwin.Scripting"_s);
    auto loaded=[&]{return QDBusReply<bool>(scripts.call(u"isScriptLoaded"_s,name)).value();};
    CHECK(loaded() && move(1070,370));
    QDBusInterface accel(u"org.kde.kglobalaccel"_s,u"/kglobalaccel"_s,u"org.kde.KGlobalAccel"_s);
    QDBusReply<QDBusObjectPath> component=accel.call(u"getComponent"_s,u"org.linuxshun.gestures"_s);
    CHECK(component.isValid());
    QDBusInterface keys(u"org.kde.kglobalaccel"_s,component.value().path(),u"org.kde.kglobalaccel.Component"_s);
    auto invoke=[&](QString key) {return keys.call(u"invokeShortcut"_s,key).type()==QDBusMessage::ReplyMessage;};
    if (mode==u"live") {
        for (int i=0;i<3;++i) {
            int n=forwarded.size();
            CHECK(put({down,report,up,report}));
            CHECK(wait([&]{return matches(n,down) && matches(n+1,up);},250));
        }
        CHECK(right(true));
        QTest::qWait(440);
        int n=forwarded.size();
        CHECK(motion(38,1120,370) && right(false));
        CHECK(wait([&]{return matches(n,down) && matches(n+1,delta(38)) && matches(n+2,up);}));
        CHECK(draw());
        CHECK(shot(u"trail-"_s,true));
        CHECK(right(false));
        CHECK(wait([&]{return portal.sent.size()>=4;}));
        CHECK(portal.sent.join(u',')==u"29,46,-46,-29");
        settings.insert(u"exclude"_s,u"org.linuxshun.gesturetest"_s);
        update();
        CHECK(move(650,370) && plain());
        settings.remove(u"exclude"_s);
        rule(u"maximize"_s,u"do"_s,u"org.linuxshun.gesturetest"_s);
        update();
        const auto bounds=QDBusReply<QRect>(probe.call(u"bounds"_s)).value();
        CHECK(bounds.isValid());
        auto settled=[&](bool full){
            return editor.isFullScreen()==full && editor.isActiveWindow() &&
                QDBusReply<bool>(probe.call(u"windowReady"_s,full,full?editor.screen()->geometry().width():bounds.width())).value();
        };
        editor.showFullScreen();
        CHECK(wait([&]{return settled(true);},180));
        CHECK(plain());
        // KWin 向插件报告的全屏状态与 Qt 窗口状态独立到达。沿用同一个动作截止时间。
        QDeadlineTimer change(2500);
        editor.showNormal();
        CHECK(wait([&]{return settled(false);},int(change.remainingTime())));
        CHECK(draw() && right(false));
        CHECK(wait([&]{return editor.isMaximized();},int(change.remainingTime())));
        change=QDeadlineTimer(2500);
        editor.showNormal();
        CHECK(wait([&]{return settled(false);},int(change.remainingTime())));
        rule(u"screenshot"_s);
        update();
        CHECK(quick() && wait([&]{return calls.contains(u"screenshot"_s);},int(change.remainingTime())));
        rule(u"close"_s);
        update();
        CHECK(move(1670,390) && plain());
        n=forwarded.size();
        CHECK(quick(1650));
        CHECK(wait([&]{return matches(n,down) && matches(n+1,delta(18)) && matches(n+2,delta(9)) && matches(n+3,up);},250));
        CHECK(editor.isVisible());
        CHECK(move(15,20) && plain());
        rule(u"copy"_s);
        update();
        QPlainTextEdit front;
        front.resize(180,120);
        front.show();
        CHECK(wait([&]{return front.isActiveWindow();}));
        QTest::qWait(120);
        CHECK(quick(430));
        CHECK(wait([&]{return editor.isActiveWindow() && portal.sent.size()==8;}));
        CHECK(shot(u"target-"_s));
        auto count=calls.count(u"screenshot"_s);
        auto left=[&](bool held) {
            auto n=forwarded.size();
            return press(BTN_LEFT,held) && wait([&]{return matches(n,key(BTN_LEFT,held));},230);
        };
        // 避开 Plasma 最外沿的热角回推，仍在上游两像素的角落范围内。
        CHECK(left(true));
        CHECK(motion(-245,1,1));
        QTest::qWait(460);
        CHECK(calls.count(u"screenshot"_s)==count);
        CHECK(left(false) && motion(245,430,370));
        QTest::qWait(90);
        CHECK(motion(-245,1,1));
        CHECK(wait([&]{return calls.count(u"screenshot"_s)==count+1;}));
        CHECK(invoke(u"gesture9000"_s));
        CHECK(wait([&]{return !loaded() && !acquired;}));
    }
    if (mode==u"recovery") {
        devices.publish(false);
        CHECK(wait([&]{return !acquired;},250));
        CHECK(wait([&]{return notes.join(u' ').contains(u"KWin 已移除");},350));
        devices.publish(true);
        CHECK(ready() && pid()==helper);
        devices.ready=false;
        CHECK(wait([&]{return !acquired;},250));
        devices.publish(true);
        CHECK(ready() && pid()==helper);
        CHECK(probe.call(u"stall"_s).type()==QDBusMessage::ReplyMessage);
        int n=forwarded.size();
        CHECK(put({down,report,up,report,delta(1),report,down,report,up,report,delta(2),report,down,report,up,report}));
        CHECK(wait([&]{return forwarded.size()>=n+8;},250));
        CHECK(matches(n,down) && matches(n+1,up) && matches(n+2,delta(1)) && matches(n+3,down) &&
            matches(n+4,up) && matches(n+5,delta(2)) && matches(n+6,down) && matches(n+7,up));
        CHECK(right(true));
        CHECK(wait([&]{return !acquired;},650));
        CHECK(matches(n+8,down) && matches(n+9,up));
        CHECK(ready() && pid()==helper);
        CHECK(bus.registerService(u"org.freedesktop.ScreenSaver"_s));
        auto lock=[&](bool locked){
            auto signal=QDBusMessage::createSignal(u"/ScreenSaver"_s,u"org.freedesktop.ScreenSaver"_s,u"ActiveChanged"_s);
            signal<<locked;
            return bus.send(signal);
        };
        CHECK(lock(true) && wait([&]{return !acquired;}));
        CHECK(portal.active);
        eis_client_disconnect(std::exchange(portal.active,nullptr));
        QTest::qWait(880);
        CHECK(portal.sessions==1 && portal.attempts==1 && !portal.active);
        CHECK(lock(false) && ready() && pid()==helper);
        CHECK(wait([&]{return portal.active && portal.sessions==2 && portal.resumed;}));
        CHECK(quick() && wait([&]{return portal.sent.size()==4;}));
        auto revoke=QDBusMessage::createSignal(portal.session,u"org.freedesktop.portal.Session"_s,u"Closed"_s);
        revoke<<QVariantMap{};
        CHECK(bus.send(revoke));
        CHECK(wait([&]{return changes.contains(u"keyboard") && !changes.value(u"keyboard").toBool();}));
        CHECK(!QFile::exists(root+u"/gestures.restore"_s));
        settings.insert(u"keyboard"_s,false);
        update();
        changes={};
        portal.granted=false;
        settings.insert(u"keyboard"_s,true);
        update();
        CHECK(wait([&]{return changes.contains(u"keyboard") && !changes.value(u"keyboard").toBool();}));
        QTest::qWait(800);
        CHECK(!portal.active && portal.attempts==3 && grabs>=5 && pid()==helper);
        CHECK(notes.filter(u"未能确认 KWin"_s).size()==1);
    }
    if (mode==u"power") {
        // 先以已确认的一段轨迹触发无确认框的两项，末帧仍是移动与松键同时到达。
        auto stroke=[&] {
            if (!move(650,370) || !right(true) || !motion(39,730,370)) return false;
            auto n=forwarded.size();
            if (!put({delta(18),delta(9),up,report})) return false;
            if (!wait([&]{return matches(n,delta(18)) && matches(n+1,delta(9));},90)) return false;
            return move(810,370);
        };
        rule(u"lock"_s);update();
        CHECK(stroke());
        CHECK(wait([&]{return power.received==QStringList{u"lock"_s};}));
        rule(u"screenoff"_s);update();
        CHECK(stroke());
        CHECK(wait([&]{return power.received==QStringList({u"lock"_s,u"screenoff"_s});}));
        auto confirmed=[&]{
            const int n=errors.count("Shortcut ready power-2");
            return quick() && wait([&]{return errors.count("Shortcut ready power-2")>n;});
        };
        rule(u"shutdown"_s);update();
        const auto escapeKeys=errors.count("Shortcut ready power-1");
        CHECK(quick());
        CHECK(shot(u"confirm-"_s));
        CHECK(wait([&]{return errors.count("Shortcut ready power-1")>escapeKeys;},100));
        device.key(KEY_ESC);
        QTest::qWait(120);
        device.key(KEY_ENTER);
        QTest::qWait(150);
        CHECK(power.received.size()==2);
        CHECK(invoke(u"rule-1"_s) && wait([&]{return portal.sent.size()==4;}));
        for (auto id:{u"sleep"_s,u"signout"_s,u"restart"_s}) {
            rule(id);update();
            CHECK(confirmed());
            CHECK(!power.received.contains(id));
            device.key(KEY_ENTER);
            CHECK(wait([&]{return power.received.contains(id);}));
        }
        rule(u"shutdown"_s);update();
        QElapsedTimer clock;clock.start();
        CHECK(quick());
        CHECK(wait([&]{return power.received.contains(u"shutdown"_s);},6000));
        CHECK(clock.elapsed()>=5000 && power.received.size()==6);
        rule(u"lock"_s);update();
        CHECK(quick());
        CHECK(wait([&]{return power.received.count(u"lock"_s)==2;}));
        rule(u"screenoff"_s);update();
        CHECK(quick());
        CHECK(wait([&]{return power.received.count(u"screenoff"_s)==2;}));
        CHECK(power.received.size()==8);
        // 无坐标时必须补回短按，不能执行关屏。迟到的坐标也不能追发动作。
        CHECK(move(650,370));
        const auto missing=forwarded.size();
        CHECK(put({down,report,delta(18),delta(9),up,report}));
        CHECK(wait([&]{return matches(missing+2,down) && matches(missing+3,up);},90));
        CHECK(move(810,370));
        QTest::qWait(550);
        CHECK(power.received.size()==8);
    }
    if (mode==u"selection") {
        rule(u"translate"_s);update();
        CHECK(quick());
        CHECK(wait([&]{return notes.join(u' ').contains(u"文字来源");}));
        CHECK(calls.isEmpty());
        qApp->clipboard()->setText(u"unrelated change"_s,QClipboard::Selection);
        rule(u"websearch"_s);update();
        CHECK(quick());
        QTest::qWait(350);
        CHECK(calls.isEmpty());
        settings.insert(u"bar"_s,true);
        rule(u"qrcode"_s);update();
        for (int pass=0;pass<4;++pass) {
            int shown=errors.count("Word bar shown");
            CHECK(select(u"Gesture test %1"_s.arg(pass)));
            CHECK(wait([&]{return errors.count("Word bar shown")>shown;}));
            int closed=errors.count("Word bar closed");
            if (pass==0) CHECK(shot(u"bar-"_s));
            QTest::qWait(110);
            QPlainTextEdit front;
            switch (pass) {
            case 0: CHECK(put({{{},EV_REL,REL_WHEEL,1},report}));break;
            case 1: qApp->clipboard()->setText(u"other text"_s,QClipboard::Selection);break;
            case 2: device.key(KEY_A);break;
            case 3: front.show();break;
            }
            CHECK(wait([&]{return errors.count("Word bar closed")>closed;}));
            if (pass==3) {
                CHECK(probe.call(u"pauseUi"_s).type()==QDBusMessage::ReplyMessage);
                CHECK(wait([&]{return errors.contains("UI pause started");},90));
                front.hide();CHECK(wait([&]{return editor.isActiveWindow();}));
            }
        }
        int bars=errors.count("Word bar shown");
        CHECK(select(u"Toolbar text"_s));
        CHECK(wait([&]{return errors.count("Word bar shown")>bars;}));
        CHECK(move(560,440) && press(BTN_LEFT,true));
        device.button(true);
        CHECK(press(BTN_LEFT,false));
        device.button(false);
        CHECK(wait([&]{return portal.sent.join(u',')==u"29,46,-46,-29";}));
        settings.insert(u"bar"_s,false);
        update();
        CHECK(select(u"Gesture test"_s));
        CHECK(draw() && right(false));
        QDeadlineTimer click(2500);
        bool visible=false;
        while (!visible && !click.hasExpired()) {
            CHECK(shot(u"qr-"_s));
            QImage qr(root+u"/screens/qr-1.png"_s);
            if (qr.isNull()) break;
            int white=0;
            for (int y=150;y<490;y+=4) for (int x=470;x<780;x+=4)
                if (qr.pixelColor(x,y).lightness()>200) ++white;
            visible=white>2000;
        }
        CHECK(visible && move(1680,230));
        device.button(true);
        device.button(false);
        CHECK(wait([]{return qApp->clipboard()->mimeData()->hasImage();},int(click.remainingTime())));
        CHECK(!qApp->clipboard()->image().isNull());
        rule(u"translate"_s);
        update();
        CHECK(draw() && right(false));
        CHECK(wait([&]{return calls.contains(u"translate_text"_s);}));
        CHECK(shot(u"translation-"_s));
        device.key(KEY_ESC);
        CHECK(shot(u"dismissed-"_s));
        CHECK(QImage(root+u"/screens/translation-1.png"_s)!=QImage(root+u"/screens/dismissed-1.png"_s));
        ignoreTranslate=true;
        CHECK(quick() && wait([&]{return calls.count(u"translate_text"_s)==2;}));
    }
    if (mode==u"history") {
        QProcess host;
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert(u"LINUXSHUN_APP_TEST"_s,u"gestures-history"_s);
        host.setProcessEnvironment(env);
        host.setProcessChannelMode(QProcess::ForwardedChannels);
        host.start(QCoreApplication::applicationDirPath()+u"/linuxshun"_s,
                   {u"--profile"_s,root+u"/profile"_s,u"--background"_s});
        CHECK(host.waitForStarted());
        auto stopHost=qScopeGuard([&]{
            if (host.state()!=QProcess::NotRunning) {
                host.terminate();
                if (!host.waitForFinished(1200)) {host.kill();host.waitForFinished(800);}
            }
        });
        auto stage=[&](const QString& name){
            return wait([&]{return QFile::exists(root+u'/' +name);},4000);
        };
        CHECK(stage(u"seed"_s));
        auto original=new QMimeData;
        original->setText(u"do not index"_s);
        original->setHtml(u"<b>private original</b>"_s);
        qApp->clipboard()->setMimeData(original);
        editor.clear();
        portal.key=[&](int code,bool on){driver.key(code,on);};
        rule(u"中A"_s,u"type"_s);update();
        for (int pass=1;pass<=2;++pass) {
            CHECK(stage(pass==1?u"type-first"_s:u"type-second"_s));
            CHECK(quick() && wait([&]{return editor.toPlainText()==u"中A"_s.repeated(pass);}));
            CHECK(wait([&]{return qApp->clipboard()->mimeData()->hasHtml();}));
            CHECK(qApp->clipboard()->text()==u"do not index" &&
                qApp->clipboard()->mimeData()->html()==u"<b>private original</b>");
        }
        CHECK(stage(u"skip-next"_s));
        // 还原经 data-control 改过选择，Qt 上一次 Ctrl+V 的旧序号会被 KWin 拒绝。
        device.key(KEY_RIGHT);
        qApp->clipboard()->setText(u"skipped"_s);
        CHECK(stage(u"record-next"_s));
        device.key(KEY_RIGHT);
        qApp->clipboard()->setText(u"recorded"_s);
        CHECK(wait([&]{return host.state()==QProcess::NotRunning;},4000));
        CHECK(host.exitStatus()==QProcess::NormalExit && host.exitCode()==0);
        portal.key={};
    }
    if (mode==u"actions") {
        auto data=new QMimeData;
        data->setText(u"original"_s);
        data->setHtml(u"<b>original</b>"_s);
        data->setData(u"application/x-test"_s,"bytes");
        qApp->clipboard()->setMimeData(data);
        portal.key=[&](int code,bool on){driver.key(code,on);};
        editor.clear();
        rule(u"中A"_s,u"type"_s);update();
        CHECK(quick());
        const bool typed=wait([&]{return editor.toPlainText()==u"中A";});
        if (!typed) qWarning()<<"Type result"<<portal.sent<<editor.isActiveWindow()<<editor.toPlainText();
        CHECK(typed);
        CHECK(portal.sent.join(u',')==u"29,47,-47,-29");
        CHECK(wait([&]{return qApp->clipboard()->mimeData()->hasHtml();}));
        CHECK(qApp->clipboard()->text()==u"original" && qApp->clipboard()->mimeData()->html()==u"<b>original</b>" &&
            qApp->clipboard()->mimeData()->data(u"application/x-test"_s)=="bytes");
        CHECK(quick() && wait([&]{return editor.toPlainText()==u"中A中A";}));
        qApp->clipboard()->setText(u"new copy"_s);
        QTest::qWait(450);
        CHECK(qApp->clipboard()->text()==u"new copy");
        auto secret=new QMimeData;
        secret->setText(u"protected"_s);
        secret->setData(u"x-kde-passwordManagerHint"_s,"secret");
        qApp->clipboard()->setMimeData(secret);
        QTest::qWait(50);
        CHECK(quick() && wait([&]{return notes.join(u' ').contains(u"保护原剪贴板");}));
        CHECK(portal.sent.size()==8 && qApp->clipboard()->text()==u"protected");
        qApp->clipboard()->clear();
        portal.key={};
        auto writeFile=[](QString name,QByteArray bytes){
            QFile file(root+u'/' +name);
            return file.open(QFile::WriteOnly) && file.write(bytes)==bytes.size()
                && file.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner);
        };
        CHECK(writeFile(u"argv"_s,"#!/bin/sh\nprintf '%s\\n' \"$#\" \"$1\" > \"$WORK/result\"\n"));
        QString query=u"two words \"quoted\" ; echo $(date)"_s;
        CHECK(select(query));
        rule(u"%WORK%/argv {query}"_s,u"run"_s);update();
        CHECK(quick() && wait([&]{return QFile::exists(root+u"/result"_s);}));
        QFile result(root+u"/result"_s);
        CHECK(result.open(QFile::ReadOnly) && result.readAll()=="1\n"+query.toUtf8()+"\n");
        CHECK(writeFile(u"demo.desktop"_s,"[Desktop Entry]\nName=demo\nType=Application\nExec=/usr/bin/touch "+root.toUtf8()+"/launched\n"));
        CHECK(select(u"demo"_s));
        rule(u"$WORK/{query}.desktop"_s,u"open"_s);update();
        CHECK(quick() && wait([&]{return QFile::exists(root+u"/launched"_s);}));
        settings.insert(u"keyboard"_s,false);
        update();
        CHECK(wait([&]{return !portal.active;}));
        portal.type=2;
        settings.insert(u"pointer"_s,true);
        update();
        CHECK(wait([&]{return portal.active && portal.sessions==2;}));
        CHECK(inputReady(true));
        int position=810;
        QList<int> locations;
        portal.move=[&](int x,int y) {
            position+=x;
            locations.append(position);
            driver.at(position,370+y);
        };
        const QStringList actions{u"leftclick"_s,u"rightclick"_s,u"middleclick"_s,u"mouseback"_s,u"mouseforward"_s,
            u"wheelup"_s,u"wheeldown"_s,u"scrollup"_s,u"scrolldown"_s};
        for (const auto& action:actions) {
            locations.clear();
            const auto finished=errors.count("Pointer finished true");
            rule(action);update();
            CHECK(quick());
            const auto restored=wait([&]{return locations.size()>=2 && position==810 && errors.count("Pointer finished true")>finished;});
            if (!restored) qWarning()<<"Pointer action failed"<<action<<locations<<position<<portal.buttons<<portal.wheels<<notes;
            CHECK(restored);
            CHECK(locations.front()==650 && arrived(810,370));
        }
        CHECK(portal.buttons==QList<int>({BTN_LEFT,-BTN_LEFT,BTN_RIGHT,-BTN_RIGHT,BTN_MIDDLE,-BTN_MIDDLE,
            BTN_SIDE,-BTN_SIDE,BTN_EXTRA,-BTN_EXTRA}));
        CHECK(portal.wheels==QList<int>({-120,120,-600,600}));
        settings.insert(u"altDrag"_s,true);
        update();
        CHECK(move(430,405));
        auto bounds=[&]{return QDBusReply<QRect>(probe.call(u"bounds"_s)).value();};
        auto startRect=bounds();
        CHECK(startRect.contains(430,405));
        driver.key(KEY_LEFTALT,1);
        CHECK(wait([&]{return QDBusReply<bool>(probe.call(u"alt"_s)).value();},500));
        auto n=frames;
        CHECK(put({key(BTN_MIDDLE,true),report,delta(60),report}));
        CHECK(wait([&]{return frames>n;},230));
        driver.at(490,405);
        CHECK(wait([&]{return errors.contains("Window move requested");}));
        CHECK(wait([&]{return !forwarded.isEmpty() && matches(forwarded.size()-1,key(BTN_MIDDLE,true));},350));
        QTest::qWait(100);
        n=frames;
        CHECK(put({delta(90),report}) && wait([&]{return frames>n;},230));
        driver.at(750,405);
        QTest::qWait(100);
        CHECK(press(BTN_MIDDLE,false));
        CHECK(wait([&]{return forwarded.size()>0 && forwarded.last().code==BTN_MIDDLE && !forwarded.last().value;},300));
        driver.key(KEY_LEFTALT,0);
        QTest::qWait(200);
        CHECK(shot(u"drag-"_s));
        auto moved=bounds();
        qInfo()<<"Dragged window"<<startRect<<moved;
        CHECK(moved.isValid() && startRect.topLeft()!=moved.topLeft());
        CHECK(move(850,490));
        QTest::qWait(170);
        CHECK(bounds()==moved);
    }
    CHECK(!errors.contains("Bug:") && !errors.contains("QObject:") && !errors.contains("QThread:"));
    rpc(u"shutdown"_s);
    const bool ended=wait([&]{return plugin.state()==QProcess::NotRunning;});
    if (!ended) {
        qWarning()<<"Shutdown acknowledged"<<acknowledged<<"queued bytes"<<plugin.bytesToWrite();
        QDir tasks(u"/proc/%1/task"_s.arg(plugin.processId()));
        for (auto id:tasks.entryList(QDir::Dirs|QDir::NoDotAndDotDot)) {
            QFile name(tasks.filePath(id+u"/comm"_s)),waitAt(tasks.filePath(id+u"/wchan"_s));
            if (name.open(QIODevice::ReadOnly) && waitAt.open(QIODevice::ReadOnly))
                qWarning()<<"Worker"<<name.readAll().trimmed()<<waitAt.readAll();
        }
    }
    CHECK(ended && acknowledged);
    CHECK(plugin.exitStatus()==QProcess::NormalExit && plugin.exitCode()==0 && wait([&]{return !loaded() && !acquired;}));
    if (mode==u"live") {
        errors.clear();
        plugin.start(QCoreApplication::applicationDirPath()+u"/gesture_probe"_s,QStringList{u"--plugin"_s});
        CHECK(plugin.waitForStarted());
        name=u"linuxshun-gestures-%1"_s.arg(plugin.processId());
        settings.insert(u"keyboard"_s,false);
        start();
        CHECK(wait([&]{return errors.contains("KWin pointer ready") && acquired;}) && loaded());
        plugin.kill();
        CHECK(plugin.waitForFinished() && wait([&]{return !loaded() && !acquired;}));
    }
    qInfo()<<"Gesture plugin session passed"<<mode;
}
