#pragma once
#include <string>
#include <utility>

namespace mouse::grant {
// 所选鼠标该接管却没在接管时的现状。record 为空表示没有适用于它的授权记录，
// 记录或设备节点换过时内容不同。
struct Situation {
    bool wanted=false,running=false,session=false,present=false;
    std::string record;
};
// 条件从不满足变为满足，或授权记录换过时给一次自动接管；同一状况下启动失败不重试。
class Takeover {
public:
    bool due(const Situation& s)
    {
        if (s.running) return false; // 运行中不记：退出后再比较
        auto now=key(s);
        if (now==last) return false;
        last=std::move(now);
        return !last.empty();
    }
    // 别处启动了助手。
    void launched(const Situation& s){last=key(s);}
private:
    static std::string key(const Situation& s){return s.wanted && s.session && s.present?s.record:std::string();}
    std::string last;
};
}
