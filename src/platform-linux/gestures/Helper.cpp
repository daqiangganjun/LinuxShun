#include "Mouse.h"
#include "Devices.h"
#include "Grant.h"
#include <linux/uinput.h>
#include <systemd/sd-login.h>
#include <systemd/sd-bus.h>
#include <sys/prctl.h>
#include <sys/socket.h>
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
    if (!mouse::limitWorker()) return 38;
    return mouse::forward(d);
}
}

int main(int argc,char** argv)
{
    // 参数只有五种形式：<设备标识>、--grant <摘要>、--remembered <摘要>、--forget、--refresh。
    const std::string command=argc>1?argv[1]:"";
    // 只给安装脚本用：规则不放行，经 pkexec 或普通用户执行一律拒绝。
    if (argc==2 && command=="--refresh") {
        struct stat st{};
        if (stat(("/proc/"+std::to_string(getppid())).c_str(),&st) ||
            !mouse::grant::refreshAllowed(geteuid(),getenv("PKEXEC_UID"),st.st_uid)) return 40;
        umask(022);
        for (const auto uid:mouse::grant::refresh({},mouse::grant::fileDigest("/proc/self/exe")))
            fprintf(stderr,"LinuxShun: removed the remembered mouse authorization of uid %u because it did not match its record. "
                "Turn it on again in the gesture settings.\n",unsigned(uid));
        return 0;
    }
    const bool granting=argc==3 && command=="--grant",remembered=argc==3 && command=="--remembered",
        forgetting=argc==2 && command=="--forget",plain=argc==2 && !command.starts_with('-');
    if (!(granting || remembered || forgetting || plain) || geteuid()!=0 || !getenv("PKEXEC_UID")) return 40;
    const char* caller=getenv("PKEXEC_UID");
    uid_t uid=0;
    auto parsed=std::from_chars(caller,caller+strlen(caller),uid);
    const pid_t parent=getppid();
    struct stat st{};
    if (!uid || parsed.ec!=std::errc() || *parsed.ptr || parent<=1 ||
        stat(("/proc/"+std::to_string(parent)).c_str(),&st) || st.st_uid!=uid) return 41;
    signal(SIGPIPE,SIG_IGN);
    umask(022);
    const mouse::grant::Store store;
    if (forgetting) return mouse::grant::forget(store,uid)?0:mouse::grant::WriteFailed;
    const std::string wanted=granting || remembered?argv[2]:"";
    const auto user=mouse::grant::userName(uid);
    auto list=mouse::enumerate();
    std::string self;
    if (plain) std::erase_if(list,[&](auto& device){return device.id!=command;});
    else {
        if (!mouse::grant::validToken(wanted) || user.empty()) return 40;
        if (remembered && !mouse::grant::granted(store,uid,user,wanted)) return mouse::grant::Invalid;
        self=mouse::grant::fileDigest("/proc/self/exe");
        std::erase_if(list,[&](auto& device){return mouse::grant::token(uid,self,device.id)!=wanted;});
    }
    if (list.size()!=1) return plain?42:mouse::grant::Changed;
    Session session;
    if (!session.bind(uid,parent,list.front().seat)) return 43;
    if (granting) return mouse::grant::write(store,uid,user,{self,list.front().id})?0:mouse::grant::WriteFailed;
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
    bool revoked=false;
    auto checked=mouse::now();
    int code=mouse::supervise(child,ends[0],[&]{
        // 免密启动的助手在授权撤销后要跟着退出。
        if (remembered && mouse::now()-checked>=500) {
            checked=mouse::now();
            revoked=!mouse::grant::granted(store,uid,user,wanted);
        }
        return revoked?-1:getppid()==parent?int(session.state()==1):-1;
    });
    if (revoked) return mouse::grant::Revoked;
    if (code) fprintf(stderr,"Mouse forwarding stopped at stage %d\n",code);
    return code;
}
