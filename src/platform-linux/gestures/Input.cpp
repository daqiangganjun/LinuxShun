#include "Input.h"
#include "i18n/NativeWords.h"
#include "desktop/Select.h"
#include "desktop/Session.h"
#include "desktop/Pointer.h"
#include "Mouse.h"
#include "Devices.h"
#include "Grant.h"
#include "Takeover.h"
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDir>
#include <QUuid>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <sys/socket.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <mutex>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace desktop {
bool nestedDevice()
{
    const auto work=qEnvironmentVariable("WORK");
    return qEnvironmentVariable("LINUXSHUN_NESTED")==u"1" && qEnvironmentVariable("WAYLAND_DISPLAY")==u"wayland-nested"
        && !work.isEmpty() && QDir::homePath()==work+u"/home"
        && qEnvironmentVariable("XDG_RUNTIME_DIR")==work+u"/run"
        && qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS").startsWith(u"unix:path="_s+work+u"/run/bus")
        && QCoreApplication::applicationDirPath()==work+u"/prefix/lib/linuxshun/plugins/linuxshun.gestures";
}
namespace {
using mouse::Kind;
using mouse::Packet;
using gestures::MouseButton;
constexpr int buttons[]={0,BTN_RIGHT,BTN_MIDDLE,BTN_SIDE,BTN_EXTRA,BTN_LEFT};
constexpr int vkeys[]={0,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2,VK_LBUTTON};
constexpr UINT press[]={WM_LBUTTONDOWN,WM_RBUTTONDOWN,WM_MBUTTONDOWN,WM_XBUTTONDOWN,WM_XBUTTONDOWN};
constexpr auto manager="/org/kde/KWin/InputDevice";
constexpr auto iface="org.kde.KWin.InputDeviceManager";

class Hook;
thread_local Hook* local=nullptr;
QThread thread;
std::mutex watcherMutex;
std::function<void(const std::string&)> watcher;
std::atomic_bool mousePaused=false;
class Hook final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.linuxshun.Gestures")
public:
#ifdef GESTURE_FIXTURE
    const QString inputService=u"org.linuxshun.TestDevices"_s;
#else
    const QString inputService=nestedDevice()?u"org.linuxshun.TestDevices"_s:u"org.kde.KWin"_s;
#endif
    InputContext shared;
    Hooks hooks;
    Response feedback;
    std::function<void()> cancel;
    QProcess helper;
    QByteArray wire;
    std::array<uint32_t,KEY_CNT> down{};
    QMap<UINT_PTR,QTimer*> timers;
    // 在输入线程上单独建一个，界面卡顿时指针回报照常到达。
    std::unique_ptr<ws::desktop::Pointer> watch=ws::desktop::detail::choose<ws::desktop::Pointer>();
    QString device,current;
    bool watching=false;
    bool remembered=false,reconnecting=false,asking=false;
    mouse::grant::Takeover takeover;
    QTimer patrol;
    std::string reported_state;
    std::deque<int64_t> attempts;
    QTimer again;
    bool ready=false,tracking=false,accepted=false,closing=false,reported=false;
    uint64_t verified=0,waitingSince=0,lastSample=0;
    MoveRequest drag;
    QUuid moveWindow;
    unsigned checkId=0;
    bool pendingCheck=false;
    QTimer beat;
    int pulse=-1;
    uint64_t lastPulse=0;
    POINT pointer{},hand{};
    int64_t rawX=0,rawY=0;
    quint64 sample=0,usedSample=0;
    Kind reply=Kind::Forward;
    QTimer tail;
    std::optional<Packet> pending;
    bool probing=false;
    explicit Hook(InputContext s,Hooks callbacks,Response report,std::function<void()> reset)
        :shared(std::move(s)),hooks(std::move(callbacks)),feedback(std::move(report)),cancel(std::move(reset))
    {
        local=this;
        setProperty("scriptName",u"linuxshun-gestures-%1"_s.arg(getpid()));
        connect(watch.get(),&ws::desktop::Pointer::moved,this,&Hook::moved);
        connect(watch.get(),&ws::desktop::Pointer::moving,this,&Hook::moving);
        auto bus=QDBusConnection::sessionBus();
        bus.connect(inputService,QString::fromLatin1(manager),QString::fromLatin1(iface),u"deviceRemoved"_s,this,SLOT(removed(QString)));
        bus.connect(inputService,QString::fromLatin1(manager),QString::fromLatin1(iface),u"deviceAdded"_s,this,SLOT(added(QString)));
        auto& session=ws::desktop::get<ws::desktop::Session>();
        shared->locked=session.locked();
        connect(&session,&ws::desktop::Session::lockedChanged,this,&Hook::screen);
        bool ok=false;
        pulse=qEnvironmentVariableIntValue("WS_GESTURE_PULSE",&ok);
        qunsetenv("WS_GESTURE_PULSE");
        if (ok && pulse>2 && !fcntl(pulse,F_SETFD,FD_CLOEXEC)) {
            auto n=new QSocketNotifier(pulse,QSocketNotifier::Read,this);
            connect(n,&QSocketNotifier::activated,this,[this,n] {
                char b;
                if (recv(pulse,&b,1,MSG_DONTWAIT)==1) {lastPulse=GetTickCount64();return;}
                n->setEnabled(false);
                lastPulse=0;
                end();
            });
        } else pulse=-1;
        beat.setInterval(55);
        connect(&beat,&QTimer::timeout,this,[this]{ping();verify();});
        again.setSingleShot(true);
        connect(&again,&QTimer::timeout,this,[this]{reconnect();});
        // 授权、切回会话、插回鼠标都不一定有事件可等，低频核对一次该不该接管。
        patrol.setInterval(1500);
        connect(&patrol,&QTimer::timeout,this,[this]{takeOver();});
        patrol.start();
        tail.setSingleShot(true);
        tail.setTimerType(Qt::PreciseTimer);
        connect(&tail,&QTimer::timeout,this,[this]{finishTail();});
        connect(&helper,&QProcess::readyReadStandardOutput,this,[this]{wire+=helper.readAllStandardOutput();receive();});
        connect(&helper,&QProcess::readyReadStandardError,this,[this]{helper.readAllStandardError();});
        connect(&helper,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if (e==QProcess::FailedToStart) stopped(127);});
        connect(&helper,&QProcess::finished,this,[this](int status,QProcess::ExitStatus how){stopped(status,how==QProcess::CrashExit);});
    }
    ~Hook() override
    {
        end();
        if (pulse>=0) close(pulse);
        local=nullptr;
    }
    void clear()
    {
        ready=false;
        pending.reset();
        tail.stop();
        rawX=rawY=0;
        if (drag) { *drag=Move::Finished;drag.reset(); }
        down.fill(0);
        for (int i=1;i<=5;++i) shared->keys[vkeys[i]]=false;
        for (auto timer:timers) timer->stop();
        ++shared->epoch;
        hooks.reset();
        cancel();
    }
    // 记录仍与所选鼠标和已装助手吻合时返回免密启动要带的摘要。
    std::string grantToken(const std::string& id) const
    {
        const auto record=mouse::grant::recorded({},getuid());
        if (!record || record->device!=id || record->helper!=mouse::grant::fileDigest(mouse::grant::helperPath)) return {};
        return mouse::grant::token(getuid(),record->helper,id);
    }
    // 本地会话在前台且未锁屏。切走时启动 pkexec 可能匹配不到规则而弹密码框。
    bool sessionReady() const
    {
        QDBusInterface session(u"org.freedesktop.login1"_s,u"/org/freedesktop/login1/session/auto"_s,
            u"org.freedesktop.login1.Session"_s,QDBusConnection::systemBus());
        return !shared->locked && session.property("Active").toBool() && !session.property("LockedHint").toBool();
    }
    mouse::grant::Situation situation() const
    {
        mouse::grant::Situation s;
        s.running=helper.state()!=QProcess::NotRunning || again.isActive();
        s.wanted=!current.isEmpty() && !shared->emergency && !mousePaused && pulse>=0
            && !qEnvironmentVariableIsSet("LINUXSHUN_NESTED");
        if (s.running || !s.wanted) return s;
        const auto id=current.toStdString();
        const auto devices=mouse::enumerate();
        if (std::ranges::count_if(devices,[&](auto& d){return d.id==id;})!=1) return s;
        s.present=true;
        const auto token=grantToken(id);
        if (token.empty()) return s;
        // 记录重写、鼠标插拔都要算作新的状况。
        const auto stamp=[](const std::string& path) {
            struct stat st{};
            return lstat(path.c_str(),&st)?std::string():std::to_string(st.st_ino)+'.'
                +std::to_string(st.st_ctim.tv_sec)+'.'+std::to_string(st.st_ctim.tv_nsec);
        };
        const auto node=std::ranges::find(devices,id,&mouse::Choice::id)->node;
        s.record=token+' '+stamp(mouse::grant::Store{}.state+'/'+std::to_string(getuid()))+' '+stamp(node);
        s.session=sessionReady();
        return s;
    }
    // 界面“手势鼠标”一行显示的真实状态。
    std::string stateCode(const mouse::grant::Situation& s) const
    {
        if (current.isEmpty()) return "off";
        if (shared->emergency) return "emergency";
        if (mousePaused) return "paused";
        if (helper.state()!=QProcess::NotRunning) return ready && accepted?"taking":asking && device.isEmpty()?"authorizing":"connecting";
        if (again.isActive()) return "connecting";
        if (!s.present) return "offline";
        if (s.record.empty()) return "grant";
        return s.session?"failed":"session";
    }
    void takeOver()
    {
        auto s=situation();
        if (takeover.due(s)) {
            qInfo("Taking over the mouse again");
            attempts.clear();
            select(current,true,true);
            s=situation();
        }
        publish(s);
    }
    void publish(const mouse::grant::Situation& s)
    {
        const auto code=stateCode(s);
        if (code==reported_state) return;
        reported_state=code;
        const std::lock_guard lock(watcherMutex);
        if (watcher) watcher(code);
    }
    bool scheduleReconnect(int status)
    {
        const int delay=mouse::grant::reconnectDelay(attempts,int64_t(GetTickCount64()));
        if (delay<0) {
            feedback(u"鼠标转发多次中断（%1），已停止自动重连。请在常规页点击重新连接。"_s.arg(status));
            return false;
        }
        qInfo("Reconnecting the mouse helper in %d ms",delay);
        again.start(delay);
        return true;
    }
    void reconnect()
    {
        if (shared->emergency || current.isEmpty() || helper.state()!=QProcess::NotRunning) return;
        if (!sessionReady()) {again.start(3000);return;}
        const auto id=current.toStdString();
        const auto devices=mouse::enumerate();
        if (std::ranges::count_if(devices,[&](auto& d){return d.id==id;})!=1) return;
        // 自动重连只走免密路径，绝不弹密码框。
        if (grantToken(id).empty()) {
            feedback(u"记住的授权已失效，没有自动重连。请在常规页点击重新连接。"_s);
            return;
        }
        select(current,true,true);
    }
    void stopped(int status,bool crashed=false)
    {
        beat.stop();
        clear();
        untrack();
        if (!closing && !shared->emergency) {
            qWarning("Mouse helper stopped, code %d",status);
            if (remembered && (mouse::grant::transient(status,crashed) || (reconnecting && status==43)))
                scheduleReconnect(status);
            else if (reconnecting)
                feedback(u"自动重连鼠标失败（%1）。请在常规页点击重新连接。"_s.arg(status));
            else if (remembered && (status==mouse::grant::Invalid || status==mouse::grant::Changed || status==127)) {
                // 免密启动没走通，回到输密码的原方式，只回退这一次。
                QTimer::singleShot(0,this,[this,id=current]{
                    if (current!=id || shared->emergency || helper.state()!=QProcess::NotRunning) return;
                    select(id,false);
                    if (helper.state()!=QProcess::NotRunning)
                        feedback(u"记住的授权没有生效，请输入密码授权。可在常规页关闭再打开“记住授权”。"_s);
                });
            } else if (status==mouse::grant::Revoked)
                feedback(u"记住的授权已撤销，鼠标已放开。需要继续使用手势时，请点击重新连接并授权。"_s);
            else if (status==9 || status==42)
                feedback(u"鼠标已离线。插回原鼠标后，请在常规页点击重新连接。"_s);
            else if (status==126 || status==127)
                feedback(u"鼠标助手未获得授权。请确认已安装 pkexec 和 KDE 授权代理，再点击重新连接。"_s);
            else feedback(u"启动或转发鼠标失败（%1）。请检查设备能力、uinput 和当前登录会话，再点击重新连接。"_s.arg(status));
        }
    }
    void end()
    {
        again.stop();
        closing=true;
        beat.stop();
        if (helper.state()!=QProcess::NotRunning) {
            send({Kind::Stop});
            helper.closeWriteChannel();
            helper.waitForFinished(750);
        }
        clear();
        untrack();
        wire.clear();
        closing=false;
    }
    void select(QString id,bool useGrant=true,bool automatic=false)
    {
        end();
        current=id;
        remembered=false;
        asking=false;
        reconnecting=automatic;
        // 用户主动发起的连接重新计次。
        if (!automatic) attempts.clear();
        shared->emergency=false;
        if (id.isEmpty()) {feedback({});return;}
#ifdef GESTURE_FIXTURE
        if (qEnvironmentVariable("LINUXSHUN_NESTED")!=u"1" || qEnvironmentVariable("WAYLAND_DISPLAY")!=u"wayland-nested"
            || QDir::homePath()!=qEnvironmentVariable("WORK")+u"/home"_s) return;
        QDBusConnection::sessionBus().registerService(u"org.linuxshun.GestureProbe"_s);
#else
        if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) {
            // 只在测试前缀用同目录的管道设备。心跳和其余输入裁决照常经过宿主。
            if (!nestedDevice() || id!=u"fixture" || pulse<0) return;
            const auto transport=QCoreApplication::applicationDirPath()+u"/gesture_device"_s;
            if (QFileInfo(transport).canonicalFilePath()!=transport || !QFileInfo(transport).isExecutable()) return;
            track();
            if (!watching) return;
            helper.start(transport,QStringList{});
            beat.start();
            return;
        }
        if (pulse<0) {feedback(u"未收到宿主心跳。请从 LinuxShun 插件页重新启用手势。"_s);return;}
        const QString assistant=u"/usr/lib/linuxshun/LinuxShunMouse"_s;
        const QFileInfo exe(assistant);
        if (!exe.isFile() || !exe.isExecutable() || exe.ownerId()!=0 || exe.canonicalFilePath()!=assistant ||
            (exe.permissions() & (QFile::WriteGroup|QFile::WriteOther))) {
            feedback(u"未找到受保护的系统鼠标助手。请安装系统包并检查 /usr/lib/linuxshun/LinuxShunMouse 的所有者和权限。"_s);
            return;
        }
        const auto devices=mouse::enumerate();
        if (std::ranges::count_if(devices,[&](auto& d){return QString::fromStdString(d.id)==id;})!=1) {
            feedback(u"所选鼠标已离线、设备身份重复或包含键盘。请刷新设备后重新选择。"_s);return;
        }
#endif
        track();
        if (!watching) {feedback((ws::linuxtexts::native("windows") ? u"KWin 指针跟踪启动失败。请检查脚本接口与运行目录权限。"_s : u"当前桌面不向程序提供指针位置，无法使用鼠标手势。"_s));return;}
#ifdef GESTURE_FIXTURE
        helper.start(QCoreApplication::applicationDirPath()+u"/gesture_device"_s,QStringList{});
#else
        QStringList args{u"--disable-internal-agent"_s,assistant,id};
        if (useGrant && mouse::grant::recorded({},getuid())) {
            if (const auto token=grantToken(id.toStdString());!token.empty()) {
                remembered=true;
                args={u"--disable-internal-agent"_s,assistant,u"--remembered"_s,QString::fromStdString(token)};
            } else if (!automatic) feedback(u"记住的授权不适用于当前鼠标或助手版本，请输入密码授权。需要免密时，请在常规页重新打开“记住授权”。"_s);
        }
        // 自动接管只走免密路径，绝不弹密码框。
        if (automatic && !remembered) return;
        asking=!remembered;
        takeover.launched(situation());
        helper.start(u"/usr/bin/pkexec"_s,args);
#endif
        beat.start();
    }
    void ping()
    {
        auto t=GetTickCount64();
#ifdef GESTURE_FIXTURE
        lastPulse=t;
#endif
        auto view=shared->view.load();
        bool alive=t-lastPulse<550 && t-shared->guiBeat.load()<360;
        if (tracking && t-lastSample>1400) tracking=false;
        const bool enabled=accepted && t-verified<170 && tracking && alive && !shared->locked && !shared->emergency;
        int mask=enabled && view && view->initialized?hooks.mask():0;
        send({Kind::Heartbeat,0,mask});
        if (!mask && ready) clear();
        if (!device.isEmpty() && alive && !shared->locked && (!accepted || !tracking || !view || !view->initialized || t-verified>=170)
            && t-waitingSince>1400 && !reported) {
            reported=true;
            feedback(u"未能确认 KWin 已接收虚拟鼠标或窗口管理权限。保持普通鼠标可用，请检查桌面条目和 KWin 输入设备。"_s);
        }
    }
    void verify()
    {
        if (device.isEmpty() || pendingCheck) return;
        pendingCheck=true;
        auto generation=++checkId;
        auto bus=QDBusConnection::sessionBus();
        auto request=QDBusMessage::createMethodCall(inputService,QString::fromLatin1(manager),u"org.freedesktop.DBus.Properties"_s,u"Get"_s);
        request<<QString::fromLatin1(iface)<<u"devicesSysNames"_s;
        auto* job=new QDBusPendingCallWatcher(bus.asyncCall(request,110),this);
        connect(job,&QDBusPendingCallWatcher::finished,this,[this,job,generation]{
            job->deleteLater();
            if (generation!=checkId) return;
            pendingCheck=false;
            QDBusPendingReply<QDBusVariant> reply=*job;
            bool present=!reply.isError() && reply.value().variant().toStringList().contains(device);
            if (present) verified=GetTickCount64();
            if (accepted!=present) {
                accepted=present;
                if (!accepted) {
                    reported=true;
                    feedback(u"KWin 未列出所选虚拟鼠标，已放开物理鼠标，正在等待设备恢复。"_s);
                }
                ping();
            }
        });
    }
    void send(Packet p)
    {
        if (helper.state()==QProcess::Running && helper.bytesToWrite()<4096)
            helper.write(reinterpret_cast<const char*>(&p),sizeof p);
    }
    void logicalMove(POINT at)
    {
        rawX=rawY=0;
        usedSample=sample;
        if (at.x==hand.x && at.y==hand.y) return;
        hand=at;
        hooks.input(WM_MOUSEMOVE,{at,0,GetTickCount64()});
    }
    void finishTail()
    {
        if (!pending) return;
        auto p=*std::exchange(pending,std::nullopt);
        if (rawX || rawY) qWarning("Gesture pointer sample was late");
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"tail completion"<<sample<<bool(rawX || rawY);
#endif
        // 没有合成器样本时不把设备计数当屏幕像素。无法确定的动作交回普通点击。
        rawX=rawY=0;
        decide(p);
        receive();
    }
    void decide(Packet p)
    {
        reply=Kind::Forward;
        UINT message=WM_MOUSEWHEEL;
        DWORD data=0;
        if (p.kind==Kind::Button || p.kind==Kind::State) {
            if (!mouse::buttonMask(p.a)) return;
            message=press[p.a-BTN_LEFT]+(p.b?0:1);
            if (p.a==BTN_SIDE || p.a==BTN_EXTRA) data=DWORD(p.a==BTN_SIDE?1:2)<<16;
            if (p.b) down[p.a]=p.serial;
            for (int i=1;i<=5;++i) if (buttons[i]==p.a) shared->keys[vkeys[i]]=p.b;
            shared->lastPointer=GetTickCount64();
            if (p.a==BTN_LEFT) {
                const auto pt=pointer;
                const auto w=WindowFromPoint(pt);
                postUi([w,pt,pressed=p.b]{buttonEvent(w,pressed,pt);});
            }
        } else data=uint32_t(p.a)<<16;
        hand=pointer;
        usedSample=sample;
        rawX=rawY=0;
        if (hooks.input(message,{pointer,data,GetTickCount64()}) && reply==Kind::Forward) reply=Kind::Suppress;
        if (drag && p.kind==Kind::Button && p.a==BTN_MIDDLE && !p.b) {
            // 请求已发出、KWin 的开始确认尚未到达，仍要让合成器收到本次松开。
            if (drag->exchange(Move::Finished)==Move::Submitted) reply=Kind::Replay;
            drag.reset();
        }
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"decision"<<p.a<<p.b<<int(reply)<<"sample"<<sample
               <<"hit/active"<<quintptr(WindowFromPoint(pointer))<<quintptr(GetForegroundWindow())
               <<"fullscreen"<<desktop::fullscreen(GetForegroundWindow());
#endif
        if (p.serial) send({reply,p.serial});
        if (p.kind!=Kind::Wheel && p.kind!=Kind::Scroll && !p.b) down[p.a]=0;
    }
    void receive()
    {
        while (!pending && wire.size()>=sizeof(Packet)) {
            Packet p;
            memcpy(&p,wire.data(),sizeof p);
            wire.remove(0,sizeof p);
            if (p.kind==Kind::Device) {
                device=u"event%1"_s.arg(p.a);
                waitingSince=GetTickCount64();
                verify();
                continue;
            }
            if (p.kind==Kind::Ready) {
                if (p.a!=mouse::protocolVersion) {
                    qWarning("Mouse helper protocol %d, expected %d",p.a,mouse::protocolVersion);
                    end();
                    feedback(u"系统里的鼠标助手和手势插件版本不一致。请重新安装 LinuxShun 系统包后点击重新连接。"_s);
                    return;
                }
                ready=true;reported=false;feedback({});
#ifdef GESTURE_FIXTURE
                qInfo("Mouse acquired");
#endif
                continue;
            }
            if (p.kind==Kind::Reset || p.kind==Kind::Waiting || p.kind==Kind::Fault || p.kind==Kind::Offline) {
                clear();
                if (p.kind==Kind::Waiting) feedback(u"等待松开鼠标按键，松开后会自动接管。"_s);
#ifdef GESTURE_FIXTURE
                qInfo("Mouse released");
#endif
                continue;
            }
            if (!ready || !accepted || shared->locked || shared->emergency) {
                if (p.serial) send({Kind::Forward,p.serial});
                continue;
            }
            if (p.kind==Kind::Motion || p.kind==Kind::Probe) {
                rawX+=p.a;rawY+=p.b;
                if (p.kind==Kind::Probe) {
                    // 长按后的移动尚未转发，先通知上游恢复拖动。
                    probing=true;
                    reply=Kind::Forward;
                    hooks.drag();
                    probing=false;
                    send({reply,p.serial});
                } else if (usedSample!=sample) logicalMove(pointer);
                continue;
            }
            if (p.kind==Kind::Button && !p.b && (rawX || rawY) && usedSample==sample) {
                pending=p;
#ifdef GESTURE_FIXTURE
                qInfo()<<GetTickCount64()<<"tail wait"<<sample;
#endif
                tail.start(24);
                return;
            }
            decide(p);
        }
    }
    void track();
    void untrack();
public slots:
#ifdef GESTURE_FIXTURE
    Q_SCRIPTABLE void checkChannel(bool pointer)
    {
        postUi([pointer]{
            if (pointer?canPoint():canPaste()) qInfo()<<"Channel ready";
        });
    }
    Q_SCRIPTABLE bool focusedAt(int x,int y)
    {
        auto w=GetForegroundWindow();
        return w && arrived(x,y) && WindowFromPoint(pointer)==w;
    }
    Q_SCRIPTABLE bool arrived(int x,int y){return tracking && pointer.x==x && pointer.y==y;}
    Q_SCRIPTABLE int helperPid(){return int(helper.processId());}
    Q_SCRIPTABLE bool alt(){return GetAsyncKeyState(VK_MENU);}
    Q_SCRIPTABLE QRect bounds(){
        auto v=shared->view.load();
        return v->windows.value(v->active).rect;
    }
    Q_SCRIPTABLE bool windowReady(bool fullscreen,int width){
        auto v=shared->view.load();
        if (!v->active) return false;
        auto w=v->windows.value(v->active);
        return w.fullscreen==fullscreen && w.rect.width()==width;
    }
    Q_SCRIPTABLE bool active(){return ready;}
    Q_SCRIPTABLE void pauseUi()
    {
        postUi([]{qInfo("UI pause started");QThread::msleep(105);});
    }
    Q_SCRIPTABLE void stall(){postUi([]{QThread::msleep(2000);});}
#endif
private:
    void moving(const QByteArray& id,bool active)
    {
        if (!drag || QUuid(id)!=moveWindow) return;
        auto sent=Move::Submitted;
        if (!active) { *drag=Move::Finished;return; }
        // KWin 开始交互式移动后归还中键，随后由原始的松开事件结束拖动。
        if (drag->compare_exchange_strong(sent,Move::Active)) send({Kind::Replay,down[BTN_MIDDLE]});
    }
    void moved(const ws::desktop::Pointer::Sample& at)
    {
        if (shared->locked) return;
#ifdef GESTURE_FIXTURE
        if (!tracking) qInfo("KWin pointer ready");
#endif
        const int x=at.pos.x(),y=at.pos.y();
        tracking=true;
        lastSample=GetTickCount64();
        auto v=shared->view.load();
        HWND hit=nullptr;
        const auto uuid=QUuid(at.window);
        if (at.window=="shell") hit=shellSurface;
        else if (!uuid.isNull()) for (auto w:v->stacking) {
            if (QUuid(v->windows.value(w).uuid)==uuid) {hit=w;break;}
        }
        shared->hit=hit;
        if (pointer.x==x && pointer.y==y && sample) return;
        shared->lastPointer=lastSample;
        pointer={x,y};
#ifdef GESTURE_FIXTURE
        qInfo()<<GetTickCount64()<<"Pointer sample"<<sample+1<<x<<y;
#endif
        ++sample;
        shared->position=uint64_t(uint32_t(x))|(uint64_t(uint32_t(y))<<32);
        if (ready && (rawX || rawY)) logicalMove(pointer);
        if (pending) {tail.stop();finishTail();}
    }
private slots:
    void screen(bool on)
    {
        shared->locked=on;
        if (on) {tracking=false;clear();}
        else waitingSince=GetTickCount64();
        if (beat.isActive()) ping();
    }
    void removed(QString name)
    {
        if (name!=device) return;
        reported=true;
        accepted=false;
        ++checkId;
        pendingCheck=false;
        ping();
        feedback(u"KWin 已移除虚拟鼠标，已停止接管。请检查连接。"_s);
    }
    void added(QString name){if (name==device) verify();}
};

void Hook::track()
    {
#ifdef GESTURE_FIXTURE
        if (!QDBusConnection::sessionBus().registerObject(u"/Gestures"_s,this,QDBusConnection::ExportScriptableSlots)) return;
#endif
        watch->track(this,true);
        watching=bool(watch->support());
        if (!watching) untrack();
    }
void Hook::untrack()
    {
        watch->track(this,false);
        watching=false;
#ifdef GESTURE_FIXTURE
        QDBusConnection::sessionBus().unregisterObject(u"/Gestures"_s);
#endif
        tracking=accepted=pendingCheck=reported=false;
        ++checkId;
        device.clear();
    }
}

QObject* startInput(InputContext shared,Hooks hooks,Response report,std::function<void()> cancel)
{
    auto bridge=new QObject;
    bridge->moveToThread(&thread);
    QObject::connect(&thread,&QThread::finished,bridge,&QObject::deleteLater);
    thread.start();
    QMetaObject::invokeMethod(bridge,[=]{
        auto hook=new Hook(shared,hooks,report,cancel);
        hook->setParent(bridge);
    });
    return bridge;
}
void pauseMouse(bool on){mousePaused=on;}
void watchMouse(std::function<void(const std::string&)> changed)
{
    const std::lock_guard lock(watcherMutex);
    watcher=std::move(changed);
}
void inputDevice(QObject* bridge,QString id,bool retry)
{
    QMetaObject::invokeMethod(bridge,[id,retry]{
        if (retry && local->helper.state()!=QProcess::NotRunning) {
            local->verify();
            local->feedback(local->ready?u"鼠标已连接。"_s:u"连接仍在进行，请确认授权与 KWin 设备状态。"_s);
            return;
        }
        local->select(id);
    });
}
void emergencyStop(QObject* bridge)
{
    QMetaObject::invokeMethod(bridge,[]{local->shared->emergency=true;local->end();});
}
void stopInput(QObject* bridge)
{
    QMetaObject::invokeMethod(bridge,[]{delete local;thread.quit();});
}
void waitInput()
{
    thread.wait();
#ifdef GESTURE_FIXTURE
    qInfo()<<GetTickCount64()<<"Input closed";
#endif
}
void abortOn(QObject* bridge){QMetaObject::invokeMethod(bridge,[]{local->hooks.abort();});}
std::optional<UINT_PTR> hookTimer(UINT_PTR id,UINT ms)
{
    if (!local) return {};
    auto& t=local->timers[id];
    if (!ms) {if (t) t->stop();return id;}
    if (!t) {
        t=new QTimer(local);
        t->setSingleShot(true);
        QObject::connect(t,&QTimer::timeout,local,[id]{local->hooks.timer(id);});
    }
    t->start(ms);
    return id;
}
void startMove(HWND target)
{
    if (!local || !local->down[BTN_MIDDLE]) return;
    local->moveWindow=QUuid(local->shared->view.load()->windows.value(target).uuid);
    local->drag=std::make_shared<std::atomic<Move>>(Move::Queued);
    requestMove(target,local->drag);
}
void replay(MouseButton button,bool click)
{
    if (!local) return;
    if (click || local->probing) local->reply=Kind::Replay;
    else if (auto serial=local->down[buttons[int(button)]]) local->send({Kind::Replay,serial});
}
void waitForDrag(MouseButton button)
{
    if (local) if (auto serial=local->down[buttons[int(button)]]) local->send({Kind::Hold,serial});
}
}
#include "Input.moc"
