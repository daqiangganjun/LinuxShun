#include "Mouse.h"
#include <unistd.h>
#include <time.h>
#include <poll.h>
#include <cerrno>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/audit.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <signal.h>
#include <algorithm>
#include <utility>

namespace mouse {
int64_t now()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000+t.tv_nsec/1000000;
}
bool writeAll(int fd,const void* data,size_t n)
{
    auto p=static_cast<const char*>(data);
    while (n) {
        auto r=::write(fd,p,n);
        if (r<0 && errno==EINTR) continue;
        if (r<=0) return false;
        n-=r;
        p+=r;
    }
    return true;
}
bool limitWorker()
{
    // 设备打开后不再允许打开路径、执行程序或重新配置虚拟设备。
    sock_filter filter[]={
        BPF_STMT(BPF_LD+BPF_W+BPF_ABS,offsetof(seccomp_data,arch)),
        BPF_JUMP(BPF_JMP+BPF_JEQ+BPF_K,AUDIT_ARCH_X86_64,1,0),
        BPF_STMT(BPF_RET+BPF_K,SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD+BPF_W+BPF_ABS,offsetof(seccomp_data,nr)),
#define ALLOW(n) BPF_JUMP(BPF_JMP+BPF_JEQ+BPF_K,SYS_##n,0,1), BPF_STMT(BPF_RET+BPF_K,SECCOMP_RET_ALLOW)
        ALLOW(read),ALLOW(write),ALLOW(close),ALLOW(poll),ALLOW(sendto),ALLOW(clock_gettime),
        // 休眠唤醒、冻结解冻后内核用它续上被打断的 poll，缺了助手会以码 4 退出。
        ALLOW(restart_syscall),
        ALLOW(exit),ALLOW(exit_group),ALLOW(rt_sigreturn),ALLOW(futex),ALLOW(brk),ALLOW(munmap),
#undef ALLOW
        BPF_JUMP(BPF_JMP+BPF_JEQ+BPF_K,SYS_ioctl,0,4),
        BPF_STMT(BPF_LD+BPF_W+BPF_ABS,offsetof(seccomp_data,args[1])),
        BPF_JUMP(BPF_JMP+BPF_JEQ+BPF_K,EVIOCGRAB,1,0),
        BPF_JUMP(BPF_JMP+BPF_JEQ+BPF_K,EVIOCGKEY(sizeof(std::bitset<KEY_CNT>)),0,1),
        BPF_STMT(BPF_RET+BPF_K,SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET+BPF_K,SECCOMP_RET_ERRNO|EPERM)
    };
    sock_fprog program{uint16_t(std::size(filter)),filter};
    return prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)==0 && prctl(PR_SET_SECCOMP,SECCOMP_MODE_FILTER,&program)==0;
}
bool Forwarder::emitButton(int code,int value)
{
    input_event events[]={{ {},EV_KEY,uint16_t(code),value },{{},EV_SYN,SYN_REPORT,0}};
    if (!sink(events)) return false;
    down[code]=value;
    return true;
}
bool Forwarder::replay(uint32_t serial)
{
    if (!serial) return false;
    for (int i=BTN_MOUSE;i<BTN_JOYSTICK;++i) {
        if (withheld[i]!=serial) continue;
        if (serial==drag) drag=0;
        withheld[i]=0;
        --held;
        return emitButton(i,1);
    }
    return true;
}
bool Forwarder::waitForDrag(uint32_t serial)
{
    if (serial && std::ranges::find(withheld,serial)!=withheld.end()) drag=serial;
    return serial!=0;
}
bool Forwarder::passThrough()
{
    bypass=true;
    while (held) {
        uint32_t oldest=UINT32_MAX;
        for (auto id:withheld) if (id) oldest=std::min(oldest,id);
        if (!replay(oldest)) return false;
    }
    return true;
}
void Forwarder::reset()
{
    for (int i=BTN_MOUSE;i<BTN_JOYSTICK;++i)
        if (down[i]) emitButton(i,0);
    down.reset();
    withheld.fill(0);
    held=mask=drag=0;
    bypass=false;
}
bool Forwarder::frame(std::span<const input_event> events)
{
    if (events.empty() || events.size()>256 || events.back().type!=EV_SYN || events.back().code!=SYN_REPORT) return false;
    std::array<input_event,256> out;
    size_t n=0;
    bool fine=false;
    for (auto e:events) {
        if (e.type==EV_REL) {
            if (e.code>=REL_CNT || !caps.axes[e.code]) return false;
            fine|=e.code==REL_WHEEL_HI_RES;
        } else if (e.type==EV_KEY) {
            if (e.code<BTN_MOUSE || e.code>=BTN_JOYSTICK || !caps.keys[e.code] || e.value<0 || e.value>1) return false;
        } else if (!(e.type==EV_SYN && e.code==SYN_REPORT) && !(e.type==EV_MSC && e.code==MSC_SCAN)) return false;
    }
    bool skipWheel=false,scrollNotified=false;
    int x=0,y=0;
    auto motion=[&] {
        const int dx=std::exchange(x,0),dy=std::exchange(y,0);
        if (bypass || !(dx || dy) || !(held || (mask&edges))) return true;
        const auto decision=ask({drag?Kind::Probe:Kind::Motion,drag?++sequence:0,dx,dy});
        if (decision==Kind::Timeout) return passThrough();
        if (decision==Kind::Replay && drag) return replay(drag);
        return decision!=Kind::Stop;
    };
    for (auto e:events) {
        if (e.type==EV_REL && (e.code==REL_X || e.code==REL_Y)) {
            auto& value=e.code==REL_X?x:y;
            value+=std::clamp(e.value,-65535,65535);
        } else {
            // 松键与移动同帧时，先提交位移，合成器才能在松键裁决时给出末点。
            const bool flush=held && (x || y) && e.type==EV_KEY;
            if (!motion()) return false;
            if (flush && n) {
                out[n++]=input_event{{},EV_SYN,SYN_REPORT,0};
                if (!sink({out.data(),n})) return false;
                n=0;
            }
        }
        if (!bypass && !scrollNotified && e.type==EV_REL && (e.code==REL_WHEEL || e.code==REL_WHEEL_HI_RES ||
            e.code==REL_HWHEEL || e.code==REL_HWHEEL_HI_RES) && !(held || (mask&edgeWheel))) {
            scrollNotified=true;
            if (ask({Kind::Scroll})==Kind::Timeout && !passThrough()) return false;
        }
        if (!bypass && e.type==EV_REL && (held || (mask&edgeWheel)) &&
            (e.code==REL_WHEEL || e.code==REL_WHEEL_HI_RES)) {
            // 同步帧中同时含有高精度滚动和兼容滚动时只判定一次。
            if (e.code==REL_WHEEL_HI_RES || !fine) {
                int delta=fine?std::clamp(e.value,-3840,3840):std::clamp(e.value,-32,32)*120;
                const auto decision=ask({Kind::Wheel,++sequence,delta});
                if (decision==Kind::Stop || (decision==Kind::Timeout && !passThrough())) return false;
                skipWheel=decision==Kind::Suppress;
            } else if (!skipWheel && fine) {
                // 兼容滚动可能先到，按同帧的高精度结果处理。
                out[n++]=e;
                continue;
            }
            if (skipWheel) {
                if (fine && e.code==REL_WHEEL_HI_RES)
                    n=std::remove_if(out.begin(),out.begin()+n,[](auto& old){return old.type==EV_REL && old.code==REL_WHEEL;})-out.begin();
                continue;
            }
        }
        if (e.type==EV_KEY) {
            const int code=e.code;
            if (!bypass && buttonMask(code)) {
                const bool decide=held || withheld[code] || (mask&buttonMask(code));
                const auto decision=ask({decide?Kind::Button:Kind::State,decide?++sequence:0,code,e.value});
                if (decision==Kind::Stop || (decision==Kind::Timeout && !passThrough())) return false;
                if (e.value && decision==Kind::Suppress && !withheld[code] && !down[code]) {
                    withheld[code]=sequence;
                    ++held;
                    continue;
                }
                if (!e.value && withheld[code]) {
                    if (drag==withheld[code]) drag=0;
                    withheld[code]=0;
                    --held;
                    if (decision!=Kind::Replay) continue;
                    if (!emitButton(code,1)) return false;
                }
            }
            down[code]=e.value;
        }
        out[n++]=e;
    }
    return n==1 || sink({out.data(),n});
}

int forward(Endpoint d)
{
    if (!d.caps.allowed() || d.eventNumber<0) return 2;
    auto report=[&](Packet p){return writeAll(d.reports,&p,sizeof(p));};
    if (!report({Kind::Device,0,d.eventNumber})) return 3;
    auto& clock=d.clock;
    int64_t ui=clock(),guard=ui,beat=ui-60,retry=ui;
    bool permitted=false,active=false,dropped=false,stop=false;
    uint32_t waiting=0;
    Kind answer=Kind::Forward;
    Forwarder* state=nullptr;
    int wanted=0;
    auto control=[&] {
        Packet p{};
        if (read(d.commands,&p,sizeof(p))!=sizeof(p)) return false;
        if (p.kind==Kind::Heartbeat && !(p.a&~all) && !p.b && !p.serial) {
            ui=clock();
            wanted=p.a;
            return true;
        }
        if (p.a || p.b) return false;
        if (!active && (p.kind==Kind::Hold || p.kind==Kind::Replay || p.kind==Kind::Forward || p.kind==Kind::Suppress)) return true;
        if (p.kind==Kind::Hold) return state->waitForDrag(p.serial);
        if (p.kind==Kind::Replay && p.serial!=waiting) return state->replay(p.serial);
        if (p.kind!=Kind::Replay && p.kind!=Kind::Suppress && p.kind!=Kind::Forward) return false;
        if (waiting && p.serial==waiting) {answer=p.kind;waiting=0;}
        return true;
    };
    auto permit=[&] {
        char ok;
        if (read(d.monitor,&ok,1)!=1) return false;
        guard=clock();
        permitted=ok!=0;
        return true;
    };
    auto enabled=[&] {
        const auto t=clock();
        return wanted && permitted && t>=ui && t>=guard && t-ui<480 && t-guard<420;
    };
    auto pause=[&] {
        wanted=0;
        waiting=0;
        return Kind::Timeout;
    };
    Forwarder f(d.caps,[&](auto es){return writeAll(d.output,es.data(),es.size_bytes());},[&](Packet p) {
        if (!report(p)) {
            if (errno!=EAGAIN) stop=true;
            return pause();
        }
        if (!p.serial) return Kind::Forward;
        waiting=p.serial;
        const auto until=clock()+90;
        while (waiting) {
            pollfd channels[]={{d.commands,POLLIN,0},{d.monitor,POLLIN,0}};
            const auto left=until-clock();
            if (!enabled() || left<=0 || left>90) return pause();
            int n=poll(channels,2,int(left));
            if (n<0 && errno==EINTR) continue;
            if (n<=0) return pause();
            if ((channels[1].revents && !permit()) || (channels[0].revents && !control())) {
                stop=true;
                return pause();
            }
            if (!enabled() || clock()>until) return pause();
        }
        return answer;
    });
    state=&f;
    std::array<input_event,256> frame;
    size_t used=0;
    Kind status=Kind::Device;
    auto change=[&](Kind next) {
        if (status==next) return true;
        if (!report({next,0,next==Kind::Ready?protocolVersion:0})) return false;
        status=next;
        return true;
    };
    auto release=[&] {
        if (!active) return true;
        if (used) {
            if (used==frame.size() || !f.passThrough()) return false;
            frame[used++]=input_event{{},EV_SYN,SYN_REPORT,0};
            if (!f.frame({frame.data(),used})) return false;
        }
        f.reset();
        used=0;
        if (!d.grab(false)) return false;
        active=false;
        if (change(Kind::Reset)) return true;
        status=Kind::Device;
        return errno==EAGAIN;
    };
    auto run=[&] {
        while (!stop) {
            auto t=clock();
            if (t<beat || t-beat>=60) {
                if (send(d.monitor,".",1,MSG_NOSIGNAL)!=1) return 3;
                beat=t;
            }
            if (t<ui || t-ui>=480) wanted=0;
            if (t<guard || t-guard>=420) permitted=false;
            if (t<retry-100) retry=t;
            if (active && !enabled()) {
                if (!f.passThrough() || !release()) return 13;
            }
            pollfd channels[]={{d.commands,POLLIN,0},{d.monitor,POLLIN,0},{d.input,short(active||dropped?POLLIN:0),0}};
            if (poll(channels,3,15)<0) {if (errno==EINTR) continue;return 4;}
            if (channels[1].revents && !permit()) return 5;
            if (channels[0].revents && !control()) return 6;
            if (channels[2].revents&(POLLHUP|POLLERR|POLLNVAL)) return 9;
            if (enabled() && !dropped && !active && clock()>=retry) {
                // 按键交接前后都核对按下状态和队列，交接不干净时让出物理设备。
                auto check=d.check();
                if (check==Handoff::Clear) {
                    if (!d.grab(true)) return 7;
                    active=true;
                    check=d.check();
                }
                if (check!=Handoff::Clear) {
                    if (active && !release()) return 13;
                    if (check==Handoff::Offline) return 9;
                    if (check==Handoff::Failure || (!change(Kind::Waiting) && errno!=EAGAIN)) return 7;
                    retry=clock()+30;
                } else if (!change(Kind::Ready)) {
                    if (errno!=EAGAIN) return 8;
                    wanted=0;
                    if (!release()) return 13;
                    continue;
                }
            }
            f.mask=wanted;
            if (!enabled() && active && !f.passThrough()) return 11;
            if (channels[2].revents&POLLIN) {
                input_event incoming[128];
                const auto n=read(d.input,incoming,sizeof(incoming));
                if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
                if (n<=0 || n%sizeof(input_event)) return 9;
                for (size_t i=0;i<n/sizeof(input_event);++i) {
                    auto e=incoming[i];
                    if (e.type==EV_SYN && e.code==SYN_DROPPED) {
                        used=0;
                        dropped=true;
                        if (!release()) return 13;
                    }
                    if (dropped) {
                        if (e.type==EV_SYN && e.code==SYN_REPORT) dropped=false;
                        continue;
                    }
                    if (!active) continue;
                    if (used==frame.size()) return 10;
                    frame[used++]=e;
                    if (e.type==EV_SYN && e.code==SYN_REPORT) {
                        if (!f.frame({frame.data(),used})) return 11;
                        used=0;
                    }
                }
            }
            if (active && (f.passing() || !enabled()) && !release()) return 13;
            if (!active && !enabled() && status!=Kind::Reset && !change(Kind::Reset) && errno!=EAGAIN) return 8;
        }
        return 6;
    };
    int code=run();
    if (active) {f.passThrough(); release();}
    change(code==9?Kind::Offline:Kind::Fault);
    return code;
}

int supervise(pid_t worker,int fd,const std::function<int()>& session,std::function<int64_t()> clock)
{
    int status=0;
    auto last=clock(),check=last-100,previous=last;
    while (true) {
        auto r=waitpid(worker,&status,WNOHANG);
        if (r==worker) return WIFEXITED(status)?WEXITSTATUS(status):20;
        if (r<0 && errno!=EINTR) return 21;
        const auto t=clock();
        if (t<previous || t-previous>300) {last=t;check=t-100;}
        previous=t;
        if (t-last>350) break;
        if (t-check>=65) {
            int ok=session();
            if (ok<0) break;
            char value=ok!=0;
            if (send(fd,&value,1,MSG_NOSIGNAL)!=1) break;
            check=t;
        }
        pollfd p{fd,POLLIN,0};
        if (poll(&p,1,25)>0) {
            char beat[32];
            if (read(fd,beat,sizeof(beat))<=0) break;
            last=clock();
        }
    }
    shutdown(fd,SHUT_RDWR);
    for (int i=0;i<6;++i) {
        if (waitpid(worker,&status,WNOHANG)==worker) return WIFEXITED(status)?WEXITSTATUS(status):22;
        usleep(5000);
    }
    kill(worker,SIGKILL);
    while (waitpid(worker,&status,0)<0 && errno==EINTR) {}
    return 23;
}
}
