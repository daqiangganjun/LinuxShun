#pragma once
#include <linux/input.h>
#include <sys/types.h>
#include <cstddef>
#include <cstdint>
#include <bitset>
#include <array>
#include <vector>
#include <span>
#include <functional>

namespace mouse {
enum class Kind : uint32_t { Heartbeat, Forward, Suppress, Replay, Stop, Ready, Button, Motion, Wheel, Reset, Device, Waiting, Offline, Fault, State, Hold, Probe, Timeout, Scroll };
// 系统安装的助手和插件要说同一套协议，Ready 包带上它。改了 Packet 或 Kind 就加一。
constexpr int protocolVersion=1;
struct Packet {
    Kind kind;
    uint32_t serial=0;
    int32_t a=0,b=0;
};
constexpr int buttonMask(int code) { return code>=BTN_LEFT && code<=BTN_EXTRA ? 1<<(code-BTN_LEFT) : 0; }
constexpr int edgeWheel=32;
constexpr int edges=64;
constexpr int all=127;
struct Caps {
    std::bitset<KEY_CNT> keys;
    std::bitset<REL_CNT> axes;
    bool absolute=false;
    bool allowed() const
    {
        if (absolute || !axes[REL_X] || !axes[REL_Y] || !keys[BTN_LEFT] || !keys[BTN_RIGHT]) return false;
        for (int i=0;i<KEY_CNT;++i)
            if (keys[i] && (i<BTN_MOUSE || i>=BTN_JOYSTICK)) return false;
        return true;
    }
};
class Forwarder {
    Caps caps;
    std::array<uint32_t,KEY_CNT> withheld{};
    std::bitset<KEY_CNT> down;
    uint32_t sequence=0;
    int held=0;
    uint32_t drag=0;
    bool bypass=false;
    using Sink=std::function<bool(std::span<const input_event>)>;
    Sink sink;
    std::function<Kind(Packet)> ask;
    bool emitButton(int code,int value);
public:
    int mask=0;
    Forwarder(Caps device,Sink output,std::function<Kind(Packet)> decide)
        : caps(device),sink(output),ask(decide) {}
    bool frame(std::span<const input_event> events);
    bool replay(uint32_t serial);
    bool waitForDrag(uint32_t serial);
    bool passThrough();
    bool passing() const {return bypass;}
    void reset();
};
int64_t now();
bool writeAll(int fd,const void* data,size_t length);
// 转发进程打开设备之后套上的系统调用白名单。
bool limitWorker();
enum class Handoff { Clear, Wait, Offline, Failure };
struct Endpoint {
    int input,output,commands,reports,monitor;
    Caps caps;
    std::function<bool(bool)> grab;
    int eventNumber;
    std::function<Handoff()> check;
    std::function<int64_t()> clock=now;
};
int forward(Endpoint device);
int supervise(pid_t worker,int fd,const std::function<int()>& session,std::function<int64_t()> clock=now);
}
