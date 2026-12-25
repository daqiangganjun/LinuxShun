#include "Mouse.h"
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

using namespace mouse;
namespace {
std::string env(const char* name)
{
    auto* s=getenv(name);
    return s?s:"";
}
int fifo(const std::string& path,int mode)
{
    struct stat st{};
    int fd=open(path.c_str(),mode|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0 || fstat(fd,&st) || !S_ISFIFO(st.st_mode) || st.st_uid!=getuid()) return -1;
    return fd;
}
}
int main()
{
    const auto work=env("WORK");
    if (work.empty() || env("HOME")!=work+"/home" || env("XDG_RUNTIME_DIR")!=work+"/run" ||
        env("WAYLAND_DISPLAY")!="wayland-nested" || env("LINUXSHUN_NESTED")!="1" ||
        !env("DBUS_SESSION_BUS_ADDRESS").starts_with("unix:path="+work+"/run/bus")) return 1;
    signal(SIGPIPE,SIG_IGN);
    int in=fifo(work+"/mouse",O_RDONLY),out=fifo(work+"/forwarded",O_WRONLY);
    int guard[2];
    if (in<0 || out<0 || socketpair(AF_UNIX,SOCK_SEQPACKET,0,guard)) return 1;
    Caps caps;
    for (auto code:{BTN_LEFT,BTN_RIGHT,BTN_MIDDLE,BTN_SIDE,BTN_EXTRA}) caps.keys.set(code);
    for (auto axis:{REL_X,REL_Y,REL_WHEEL,REL_WHEEL_HI_RES}) caps.axes.set(axis);
    std::jthread monitor([&](std::stop_token stop){
        while (!stop.stop_requested()) {
            if (send(guard[0],".",1,MSG_NOSIGNAL)<0) break;
            pollfd channel{guard[0],POLLIN,0};
            char c;
            if (poll(&channel,1,70)>0 && read(guard[0],&c,1)!=1) break;
        }
    });
    auto grab=[out](bool on) {
        input_event marker{{},EV_SYN,SYN_CONFIG,int(on)};
        return writeAll(out,&marker,sizeof marker);
    };
    return forward({in,out,0,1,guard[1],caps,grab,73,[]{return Handoff::Clear;}});
}
