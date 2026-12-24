#include "Devices.h"
#include "Mouse.h"
#include <libudev.h>
#include <charconv>
#include <string_view>
#include <memory>
#include <cstring>

namespace mouse {
namespace {
template<size_t N> bool bits(const char* raw,std::bitset<N>& out)
{
    if (!raw) return false;
    size_t bit=0;
    std::string_view s(raw);
    while (!s.empty()) {
        size_t first=s.find_last_of(' ')+1;
        unsigned long value=0;
        auto end=s.data()+s.size();
        auto r=std::from_chars(s.data()+first,end,value,16);
        if (r.ec!=std::errc() || r.ptr!=end || bit>=N) return false;
        for (int j=0;j<int(sizeof(value)*8) && bit<N;++bit,++j)
            out[bit]=(value>>j)&1;
        s=s.substr(0,first?first-1:0);
    }
    return true;
}
}

int virtualEvent(const char* input,const std::string& seat)
{
    std::unique_ptr<udev,decltype(&udev_unref)> u(udev_new(),udev_unref);
    if (!u) return -1;
    std::unique_ptr<udev_device,decltype(&udev_device_unref)> parent(
        udev_device_new_from_subsystem_sysname(u.get(),"input",input),udev_device_unref);
    if (!parent) return -1;
    std::unique_ptr<udev_enumerate,decltype(&udev_enumerate_unref)> scan(udev_enumerate_new(u.get()),udev_enumerate_unref);
    if (!scan) return -1;
    udev_enumerate_add_match_parent(scan.get(),parent.get());
    udev_enumerate_add_match_sysname(scan.get(),"event*");
    if (udev_enumerate_scan_devices(scan.get())<0) return -1;
    udev_list_entry* row;
    udev_list_entry_foreach(row,udev_enumerate_get_list_entry(scan.get())) {
        std::unique_ptr<udev_device,decltype(&udev_device_unref)> event(
            udev_device_new_from_syspath(u.get(),udev_list_entry_get_name(row)),udev_device_unref);
        if (!event || udev_device_get_is_initialized(event.get())<=0) continue;
        auto assigned=udev_device_get_property_value(event.get(),"ID_SEAT");
        auto mouse=udev_device_get_property_value(event.get(),"ID_INPUT_MOUSE");
        if (mouse && !strcmp(mouse,"1") && (assigned?assigned:"seat0")==seat &&
            !udev_device_get_property_value(event.get(),"LIBINPUT_IGNORE_DEVICE")) {
            const char* name=udev_device_get_sysname(event.get());
            if (!name || strncmp(name,"event",5)) continue;
            int number=-1;
            auto parsed=std::from_chars(name+5,name+strlen(name),number);
            if (parsed.ec==std::errc() && !*parsed.ptr) return number;
        }
    }
    return -1;
}

std::vector<Choice> enumerate()
{
    std::vector<Choice> result;
    std::unique_ptr<udev,decltype(&udev_unref)> u(udev_new(),udev_unref);
    if (!u) return result;
    std::unique_ptr<udev_enumerate,decltype(&udev_enumerate_unref)> scan(udev_enumerate_new(u.get()),udev_enumerate_unref);
    if (!scan) return result;
    udev_enumerate_add_match_subsystem(scan.get(),"input");
    udev_enumerate_add_match_sysname(scan.get(),"event*");
    if (udev_enumerate_scan_devices(scan.get())<0) return result;
    udev_list_entry* row;
    udev_list_entry_foreach(row,udev_enumerate_get_list_entry(scan.get())) {
        const char* sys=udev_list_entry_get_name(row);
        if (!sys || strstr(sys,"/virtual/")) continue;
        std::unique_ptr<udev_device,decltype(&udev_device_unref)> dev(udev_device_new_from_syspath(u.get(),sys),udev_device_unref);
        if (!dev) continue;
        auto prop=[&](const char* key){
            auto v=udev_device_get_property_value(dev.get(),key);
            return std::string(v?v:"");
        };
        const auto node=udev_device_get_devnode(dev.get());
        auto parent=udev_device_get_parent(dev.get());
        if (!parent || !node || !std::string_view(node).starts_with("/dev/input/event") ||
            prop("ID_INPUT_MOUSE")!="1" || !prop("ID_INPUT_KEYBOARD").empty() || !prop("ID_INPUT_TOUCHPAD").empty()) continue;
        Caps c;
        std::bitset<ABS_CNT> abs;
        if (!bits(udev_device_get_sysattr_value(parent,"capabilities/key"),c.keys)
            || !bits(udev_device_get_sysattr_value(parent,"capabilities/rel"),c.axes)
            || !bits(udev_device_get_sysattr_value(parent,"capabilities/abs"),abs) || abs.any() || !c.allowed()) continue;
        auto attr=[&](const char* key){
            auto v=udev_device_get_sysattr_value(parent,key);
            return std::string(v?v:"");
        };
        auto seat=prop("ID_SEAT");
        if (seat.empty()) seat="seat0";
        const auto name=attr("name");
        if (name.empty() || name.starts_with("LinuxShun") || (prop("ID_PATH").empty() && attr("uniq").empty())) continue;
        auto id=prop("ID_PATH")+"|"+attr("phys")+"|"+prop("ID_SERIAL")+"|"+attr("uniq")+"|"+attr("modalias");
        if (id.size()>1500 || id.find_first_of("\n\r")!=std::string::npos) continue;
        result.push_back({id,name,node,seat,udev_device_get_devnum(dev.get())});
    }
    return result;
}
}
