#include "Mouse.h"
#include "Gesture.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <csignal>
#include <thread>
#include <utility>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>

using namespace mouse;
using namespace std::chrono;
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"Mouse test failed at %d: %s\n",__LINE__,#x);exit(1);}} while(false)
namespace {
Caps capabilities()
{
    Caps caps;
    for (int k:{BTN_LEFT,BTN_RIGHT,BTN_MIDDLE,BTN_SIDE,BTN_EXTRA}) caps.keys.set(k);
    for (int a:{REL_X,REL_Y,REL_WHEEL,REL_WHEEL_HI_RES,REL_HWHEEL}) caps.axes.set(a);
    return caps;
}
constexpr input_event syncEvent{{},EV_SYN,SYN_REPORT,0};
constexpr input_event mouseDown{{},EV_KEY,BTN_RIGHT,1};
constexpr input_event mouseUp{{},EV_KEY,BTN_RIGHT,0};
void rules()
{
    auto caps=capabilities();
    CHECK(caps.allowed());
    for (int key:{KEY_A,KEY_ESC,KEY_F5,KEY_VOLUMEUP,KEY_POWER,BTN_TOUCH,BTN_STYLUS,BTN_GAMEPAD}) {
        caps.keys.set(key);
        CHECK(!caps.allowed());
        caps.keys.reset(key);
    }
    caps.absolute=true;
    CHECK(!caps.allowed());
    caps.absolute=false;
    std::vector<input_event> captured;
    gestures::GestureSession session;
    gestures::Settings settings;
    settings.buttons={gestures::MouseButton::Right};
    settings.rules=gestures::defaultRules();
    int x=100,y=100;
    std::string gesture;
    std::vector<Packet> messages;
    Forwarder forwarder(caps,[&](auto frame){captured.insert(captured.end(),frame.begin(),frame.end());return true;},
        [&](Packet p) {
            gestures::SessionResult r;
            messages.push_back(p);
            if (p.kind==Kind::Probe) r=session.heldMotion();
            else if (p.kind==Kind::Motion) r=session.onMove(x+=p.a,y+=p.b);
            else if (p.kind==Kind::Button && p.b) {
                r=session.onButtonDown(gestures::MouseButton::Right,x,y,6,24,true,settings,{},true);
            } else if (p.kind==Kind::Button) r=session.onButtonUp(gestures::MouseButton::Right,x,y);
            else return Kind::Forward;
            if (r.event==gestures::SessionResult::Event::PressThrough) return Kind::Replay;
            if (r.event==gestures::SessionResult::Event::Click) return Kind::Replay;
            if (r.event==gestures::SessionResult::Event::End) gesture=r.gesture;
            return r.swallow?Kind::Suppress:Kind::Forward;
        });
    forwarder.mask=buttonMask(BTN_RIGHT);
    auto event=[&](input_event e) {input_event data[]={e,syncEvent};CHECK(forwarder.frame(data));};
    event(mouseDown);
    CHECK(captured.empty());
    event(mouseUp);
    CHECK(captured.size()==4 && captured[0].value && !captured[2].value && captured[0].code==BTN_RIGHT);
    captured.clear();
    event(mouseDown);
    for(int i=0;i<10;++i) event({{},EV_REL,REL_X,-9});
    event(mouseUp);
    CHECK(gesture=="L" && captured.size()==20);
    captured.clear();
    event(mouseDown);
    auto result=session.onHoldTimer();
    CHECK(result.startHoldTimer && result.longHold && session.state()==gestures::GestureSession::State::Held);
    CHECK(forwarder.waitForDrag(messages.back().serial));
    event({{},EV_REL,REL_X,8});
    event(mouseUp);
    CHECK(captured.size()==6 && captured[0].value && captured[2].value==8 && !captured[4].value);
    captured.clear();
    event({{},EV_KEY,BTN_LEFT,1});
    forwarder.reset();
    CHECK(captured.size()==4 && captured[2].code==BTN_LEFT && !captured[2].value);
    input_event invalid[]={{{},EV_KEY,KEY_C,1},syncEvent};
    CHECK(!forwarder.frame(invalid));
    auto count=captured.size();
    CHECK(forwarder.replay(9999) && captured.size()==count);
    messages.clear();
    Forwarder combined(caps,[](auto){return true;},[&](Packet p){
        messages.push_back(p);
        return p.kind==Kind::Button && p.a==BTN_RIGHT?Kind::Suppress:Kind::Forward;
    });
    combined.mask=buttonMask(BTN_RIGHT);
    input_event same[]={mouseDown,{{},EV_REL,REL_X,2},{{},EV_REL,REL_X,8},{{},EV_KEY,BTN_SIDE,1},mouseUp,
                        {{},EV_KEY,BTN_SIDE,0},syncEvent};
    CHECK(combined.frame(same));
    CHECK(messages.size()==5 && messages[0].kind==Kind::Button && messages[1].kind==Kind::Motion && messages[1].a==10);
    CHECK(messages.back().kind==Kind::State && messages.back().a==BTN_SIDE && messages.back().b==0);
}

struct Pair {
    int fd[2];
    Pair(){CHECK(!pipe2(fd,O_CLOEXEC));}
    void closeEnd(int i){if (fd[i]>=0) close(std::exchange(fd[i],-1));}
    ~Pair(){closeEnd(0);closeEnd(1);}
    void put(const auto& v){CHECK(writeAll(fd[1],&v,sizeof v));}
    void get(auto& v){
        pollfd p{fd[0],POLLIN,0};
        CHECK(poll(&p,1,1100)==1);
        size_t have=0;
        while (have<sizeof v) {
            auto n=read(fd[0],reinterpret_cast<char*>(&v)+have,sizeof v-have);
            CHECK(n>0);
            have+=n;
        }
    }
};
void roundtrip(int mode)
{
    Pair physical,virtualMouse,commands,reports,grab;
    int guard[2];
    CHECK(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,guard));
    int child=fork();
    CHECK(child>=0);
    if (!child) {
        close(guard[0]);
        commands.closeEnd(1);
        physical.closeEnd(1);
        int attempt=0;
        auto jump=now()+150;
        Endpoint e{physical.fd[0],virtualMouse.fd[1],commands.fd[0],reports.fd[1],guard[1],capabilities(),
            [&](bool enabled){grab.put(enabled);return enabled || mode!=8;},73,
            [&]{
                ++attempt;
                if (mode==10 && attempt==1) return Handoff::Wait;
                if (mode==11 && attempt==2) return Handoff::Wait;
                return Handoff::Clear;
            },
            [&]{return now()+(mode==12 && now()>=jump?7200000:0);}};
        _exit(forward(e));
    }
    close(guard[1]);
    physical.closeEnd(0);
    commands.closeEnd(0);
    reports.closeEnd(1);
    virtualMouse.closeEnd(1);
    grab.closeEnd(1);
    auto permit=[&](bool ok){CHECK(send(guard[0],&ok,1,MSG_NOSIGNAL)==1);};
    auto pulse=[&]{commands.put(Packet{Kind::Heartbeat,0,buttonMask(BTN_RIGHT)});};
    Packet device{};
    reports.get(device);
    CHECK(device.kind==Kind::Device && device.a==73);
    permit(true);
    pulse();
    bool active=false;
    grab.get(active);
    CHECK(active);
    auto ready=[&]{
        Packet packet{};
        for (int i=0;i<10;++i) {
            reports.get(packet);
            if (packet.kind==Kind::Ready) return;
        }
        CHECK(false);
    };
    if (mode==11) {
        grab.get(active);
        CHECK(!active);
        grab.get(active);
        CHECK(active);
    }
    ready();
    const auto start=steady_clock::now();
    if (mode==14) {
        commands.closeEnd(1);
        CHECK(supervise(child,guard[0],[]{return 1;})!=23);
        close(guard[0]);
        return;
    }
    if (mode==1) {
        CHECK(kill(child,SIGSTOP)==0);
        CHECK(supervise(child,guard[0],[]{return 1;})==23);
        CHECK(steady_clock::now()-start<850ms);
        close(guard[0]);
        return;
    }
    if (mode==0) {
        std::vector<double> times;
        for (int i=0;i<8000;++i) {
            input_event events[]={{{},EV_REL,REL_X,i%8-4},{{},EV_REL,REL_Y,2},syncEvent};
            input_event back[3];
            if (i%64==0) {pulse(); permit(true);}
            const auto before=steady_clock::now();
            physical.put(events);
            virtualMouse.get(back);
            times.push_back(duration<double,std::micro>(steady_clock::now()-before).count());
            CHECK(!memcmp(events,back,sizeof events));
        }
        std::ranges::sort(times);
        printf("Pipe -> worker -> pipe: 8000 reports p50 %.1f us p95 %.1f us p99 %.1f us, rate %.0f reports/s\n",
            times[4000],times[7600],times[7920],8000./duration<double>(steady_clock::now()-start).count());
        for (int code:{BTN_SIDE,BTN_EXTRA,BTN_LEFT,BTN_MIDDLE}) {
            input_event events[]={{{},EV_KEY,uint16_t(code),1},syncEvent,{{},EV_KEY,uint16_t(code),0},syncEvent};
            physical.put(events);
            input_event back[4];
            virtualMouse.get(back);
            CHECK(!memcmp(events,back,sizeof events));
            Packet pressed,released;
            reports.get(pressed); reports.get(released);
            CHECK(pressed.kind==Kind::State && pressed.a==code && pressed.b==1);
            CHECK(released.kind==Kind::State && released.a==code && released.b==0);
        }
        input_event wheel[]={{{},EV_REL,REL_WHEEL_HI_RES,120},{{},EV_REL,REL_WHEEL,1},{{},EV_REL,REL_HWHEEL,-1},syncEvent};
        input_event result[4];
        physical.put(wheel);
        virtualMouse.get(result);
        CHECK(!memcmp(wheel,result,sizeof wheel));
        Packet scroll;reports.get(scroll);CHECK(scroll.kind==Kind::Scroll);
        std::vector<double> clicks;
        for (int i=0;i<200;++i) {
            if (i%20==0) {pulse();permit(true);}
            for (auto e:{mouseDown,mouseUp}) {
                input_event frame[]={e,syncEvent};
                auto before=steady_clock::now();
                physical.put(frame);
                Packet request;
                reports.get(request);
                CHECK(request.kind==Kind::Button && request.a==BTN_RIGHT && request.b==e.value);
                commands.put(Packet{e.value?Kind::Suppress:Kind::Replay,request.serial});
                if (!e.value) {
                    virtualMouse.get(result);
                    CHECK(result[0].value && !result[2].value);
                    clicks.push_back(duration<double,std::micro>(steady_clock::now()-before).count());
                }
            }
        }
        std::ranges::sort(clicks);
        printf("Decision + click replay after release: p50 %.1f us p99 %.1f us\n",clicks[100],clicks[198]);
        commands.closeEnd(1);
    }
    if (mode==2) physical.closeEnd(1);
    if (mode==3) permit(false);
    if (mode==4) {
        input_event loss[]={{{},EV_SYN,SYN_DROPPED,0},mouseDown,{{},EV_SYN,SYN_DROPPED,0},mouseUp,syncEvent};
        physical.put(loss);
    }
    if (mode==5) {close(guard[0]);guard[0]=-1;}
    if (mode==6) {for (int i=0;i<9;++i){permit(true);usleep(55000);}}
    if (mode==7) {
        input_event batch[]={mouseDown,syncEvent,{{},EV_REL,REL_WHEEL,1},syncEvent,mouseUp,syncEvent,{{},EV_REL,REL_X,5},syncEvent};
        physical.put(batch);
        Packet p;
        reports.get(p);
        CHECK(p.kind==Kind::Button);
        commands.put(Packet{Kind::Suppress,p.serial});
        reports.get(p);
        CHECK(p.kind==Kind::Wheel);
        input_event copy[8];
        virtualMouse.get(copy);
        CHECK(!memcmp(copy,batch,sizeof batch));
        commands.put(Packet{Kind::Suppress,p.serial});
    }
    if (mode==8) permit(false);
    if (mode==9) commands.put(Packet{Kind::Replay,1,KEY_A,1});
    if (mode==10 || mode==11) {
        input_event click[]={mouseDown,syncEvent,mouseUp,syncEvent};
        physical.put(click);
        Packet p;
        for (int i=0;i<2;++i) {
            reports.get(p);
            CHECK(p.kind==Kind::Button && p.b==1-i);
            commands.put(Packet{i?Kind::Replay:Kind::Suppress,p.serial});
        }
        input_event copy[4];
        virtualMouse.get(copy);
        CHECK(!memcmp(click,copy,sizeof click));
        commands.closeEnd(1);
    }
    if (mode==13) commands.put(Packet{Kind::Heartbeat});
    grab.get(active);
    CHECK(!active);
    if (mode!=0) CHECK(steady_clock::now()-start<850ms);
    if (mode==3 || mode==4 || mode==6 || mode==7 || mode==12 || mode==13) {
        if (mode==6) {
            auto deadline=now()+1600;
            while (now()<deadline) {permit(true);usleep(50000);}
        }
        permit(true);
        pulse();
        grab.get(active);
        CHECK(active);
        ready();
        input_event check[]={mouseDown,syncEvent,mouseUp,syncEvent};
        physical.put(check);
        Packet p;
        reports.get(p);
        CHECK(p.kind==Kind::Button && p.b==1);
        commands.put(Packet{Kind::Suppress,p.serial});
        reports.get(p);
        CHECK(p.kind==Kind::Button && p.b==0);
        commands.put(Packet{Kind::Replay,p.serial});
        input_event copy[4];
        virtualMouse.get(copy);
        CHECK(!memcmp(check,copy,sizeof check));
    }
    if (mode==8) {
        int status=0;
        CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==13);
        close(guard[0]);
        return;
    }
    commands.closeEnd(1);
    close(guard[0]);
    int status=0;
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status));
}
}
// 进程在 poll 里被停住再继续（休眠唤醒、会话冻结同此路径），白名单内不应报错。
void resumedPoll()
{
    int pipes[2];
    CHECK(!pipe(pipes));
    auto pid=fork();
    CHECK(pid>=0);
    if (!pid) {
        pollfd p{pipes[0],POLLIN,0};
        if (!limitWorker()) _exit(2);
        _exit(poll(&p,1,600)==0?0:1);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    int status=0;
    CHECK(!kill(pid,SIGSTOP) && waitpid(pid,&status,WUNTRACED)==pid && WIFSTOPPED(status));
    CHECK(!kill(pid,SIGCONT) && waitpid(pid,&status,0)==pid);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status)==0);
    close(pipes[0]);
    close(pipes[1]);
}
int main()
{
    signal(SIGPIPE,SIG_IGN);
    int pair[2];
    CHECK(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    auto pid=fork();
    CHECK(pid>=0);
    if (!pid) {
        close(pair[0]);
        for (int i=0;i<10;++i) {
            char permit;
            if (read(pair[1],&permit,1)!=1 || !permit || write(pair[1],".",1)!=1) _exit(1);
        }
        _exit(0);
    }
    close(pair[1]);
    auto jump=now()+130;
    CHECK(supervise(pid,pair[0],[]{return 1;},[=]{return now()+(now()>=jump?7200000:0);})==0);
    close(pair[0]);
    rules();
    resumedPoll();
    for (int scenario=0;scenario<=14;++scenario) roundtrip(scenario);
    puts("Mouse forwarding, watchdog, disconnect, seat loss, dropped frames and heartbeat tests passed");
}
