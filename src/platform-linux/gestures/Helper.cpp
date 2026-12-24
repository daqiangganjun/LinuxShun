#include "Mouse.h"
#include "Devices.h"
#include <linux/uinput.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <linux/audit.h>
#include <systemd/sd-login.h>
#include <systemd/sd-bus.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <signal.h>
#include <grp.h>
#include <fcntl.h>
#include <unistd.h>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace {
constexpr auto service="org.freedesktop.login1";
constexpr auto manager="/org/freedesktop/login1";
constexpr auto api="org.freedesktop.login1.Manager";
class Session {
    sd_bus* bus=nullptr;
    std::string path,id;
    int flag(const char* obj,const char* iface,const char* key)
    {
        int n=0;
        return sd_bus_get_property_trivial(bus,service,obj,iface,key,nullptr,'b',&n)<0?-1:n;
    }
public:
    ~Session(){sd_bus_unref(bus);}
    bool bind(uid_t uid,pid_t owner,const std::string& seat)
    {
        char* s=nullptr;
        if (sd_pid_get_session(owner,&s)<0 && sd_uid_get_display(uid,&s)<0) return false;
        id=s;
        free(s);
        uid_t sessionOwner;
        if (sd_session_get_uid(id.c_str(),&sessionOwner)<0 || sessionOwner!=uid ||
            sd_session_is_remote(id.c_str())!=0 || sd_session_get_type(id.c_str(),&s)<0) return false;
        bool ok=!strcmp(s,"wayland");
        free(s);
        if (!ok || sd_session_get_seat(id.c_str(),&s)<0) return false;
        ok=seat==s;
        free(s);
        if (!ok || sd_bus_default_system(&bus)<0 || sd_bus_set_method_call_timeout(bus,85000)<0) return false;
        sd_bus_message* reply=nullptr;
        if (sd_bus_call_method(bus,service,manager,api,"GetSession",nullptr,&reply,"s",id.c_str())<0) return false;
        const char* object=nullptr;
        if (sd_bus_message_read(reply,"o",&object)>0) path=object;
        sd_bus_message_unref(reply);
        return !path.empty() && state()==1;
    }
    int state()
    {
        int active=sd_session_is_active(id.c_str());
        if (active<=0) return active;
        int locked=flag(path.c_str(),"org.freedesktop.login1.Session","LockedHint");
        int sleep=flag(manager,api,"PreparingForSleep");
        return locked<0 || sleep<0 ? -1 : !locked && !sleep;
    }
};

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

int worker(const mouse::Choice& chosen,int monitor,pid_t supervisor)
{
    int in=open(chosen.node.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    mouse::Caps caps;
    struct stat st{};
    std::bitset<EV_CNT> kinds;
    input_id identity{};
    if (in<0 || fstat(in,&st) || !S_ISCHR(st.st_mode) || st.st_rdev!=chosen.number ||
        ioctl(in,EVIOCGBIT(0,sizeof(kinds)),&kinds)<0 || kinds[EV_ABS] ||
        ioctl(in,EVIOCGBIT(EV_KEY,sizeof(caps.keys)),&caps.keys)<0 ||
        ioctl(in,EVIOCGBIT(EV_REL,sizeof(caps.axes)),&caps.axes)<0 ||
        ioctl(in,EVIOCGID,&identity)<0 || identity.bustype==BUS_VIRTUAL || !caps.allowed()) return 30;
    auto current=mouse::enumerate();
    if (std::ranges::none_of(current,[&](auto& c){return c.node==chosen.node && c.id==chosen.id && c.number==chosen.number && c.seat==chosen.seat;})) return 31;
    int out=open("/dev/uinput",O_WRONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if (out<0 || ioctl(out,UI_SET_EVBIT,EV_KEY) || ioctl(out,UI_SET_EVBIT,EV_REL)) return 32;
    for (int i=BTN_MOUSE;i<BTN_JOYSTICK;++i)
        if (caps.keys[i] && ioctl(out,UI_SET_KEYBIT,i)) return 33;
    for (int i=0;i<REL_CNT;++i)
        if (caps.axes[i] && ioctl(out,UI_SET_RELBIT,i)) return 34;
    if (kinds[EV_MSC] && (ioctl(out,UI_SET_EVBIT,EV_MSC) || ioctl(out,UI_SET_MSCBIT,MSC_SCAN))) return 35;
    uinput_setup config{};
    config.id=identity;
    snprintf(config.name,sizeof(config.name),"LinuxShun %.60s",chosen.name.c_str());
    if (ioctl(out,UI_DEV_SETUP,&config) || ioctl(out,UI_DEV_CREATE)) return 36;
    char virtualId[80]{};
    if (ioctl(out,UI_GET_SYSNAME(sizeof virtualId),virtualId)<0) return 39;
    if (setgroups(0,nullptr) || setresgid(65534,65534,65534) || setresuid(65534,65534,65534)
        || prctl(PR_SET_DUMPABLE,0) || prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=supervisor) return 37;
    if (fcntl(STDOUT_FILENO,F_SETFL,O_NONBLOCK)<0) return 38;
    // 给合成器留出时间枚举新设备，独占前丢弃已由原设备传给合成器的事件。
    const auto started=mouse::now();
    int event=-1;
    while ((event=mouse::virtualEvent(virtualId,chosen.seat))<0) {
        if (mouse::now()-started>1250 || send(monitor,".",1,MSG_NOSIGNAL)!=1) return 39;
        usleep(25000);
    }
    // 清掉授权等待期的旧活动状态，收到新的许可才准许独占。
    char old;
    while (recv(monitor,&old,1,MSG_DONTWAIT)>0) {}
    if (send(monitor,".",1,MSG_NOSIGNAL)!=1) return 39;
    mouse::Endpoint d{in,out,0,1,monitor,caps,
        [in](bool on){return !ioctl(in,EVIOCGRAB,on?1:0);},event,
        [in]{
            using mouse::Handoff;
            std::bitset<KEY_CNT> pressed{};
            if (ioctl(in,EVIOCGKEY(sizeof(pressed)),&pressed)<0)
                return errno==ENODEV?Handoff::Offline:Handoff::Failure;
            input_event events[128];
            bool changed=false;
            for (int i=0;i<64;++i) {
                auto n=read(in,events,sizeof events);
                if (n<0 && errno==EAGAIN) return pressed.any() || changed?Handoff::Wait:Handoff::Clear;
                if (n<0 && errno==EINTR) continue;
                if (n<=0) return Handoff::Offline;
                for (size_t k=0;k<n/sizeof(input_event);++k)
                    if (events[k].type==EV_KEY || (events[k].type==EV_SYN && events[k].code==SYN_DROPPED)) changed=true;
            }
            return Handoff::Wait;
        }};
    if (!limitWorker()) return 38;
    return mouse::forward(d);
}
}

int main(int argc,char** argv)
{
    if (argc!=2 || geteuid()!=0 || !getenv("PKEXEC_UID")) return 40;
    const char* caller=getenv("PKEXEC_UID");
    uid_t uid=0;
    auto parsed=std::from_chars(caller,caller+strlen(caller),uid);
    const pid_t parent=getppid();
    struct stat st{};
    if (!uid || parsed.ec!=std::errc() || *parsed.ptr || parent<=1 ||
        stat(("/proc/"+std::to_string(parent)).c_str(),&st) || st.st_uid!=uid) return 41;
    signal(SIGPIPE,SIG_IGN);
    auto list=mouse::enumerate();
    std::erase_if(list,[&](auto& device){return device.id!=argv[1];});
    if (list.size()!=1) return 42;
    Session session;
    if (!session.bind(uid,parent,list.front().seat)) return 43;
    int ends[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,ends)) return 44;
    auto supervisor=getpid();
    auto child=fork();
    if (child<0) return 45;
    if (!child) {
        close(ends[0]);
        // 子进程不能继承系统总线或任何别的特权描述符。
        if (dup2(ends[1],3)<0 || close_range(4,~0U,0)) _exit(46);
        _exit(worker(list.front(),3,supervisor));
    }
    close(ends[1]);
    int code=mouse::supervise(child,ends[0],[&]{return getppid()==parent?int(session.state()==1):-1;});
    if (code) fprintf(stderr,"Mouse forwarding stopped at stage %d\n",code);
    return code;
}
