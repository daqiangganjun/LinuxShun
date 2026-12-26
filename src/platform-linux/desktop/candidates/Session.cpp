#include "../common/Session.h"
#include "../none/Stubs.h"

namespace ws::desktop {
std::vector<Candidate<Session>> Session::candidates()
{
    // 隔离测试没有系统总线，logind 的替身在会话总线上。
    return {{"freedesktop", [] { return makeSession({qgetenv("LINUXSHUN_NESTED") == "1"}); }}};
}
std::unique_ptr<Session> Session::none(Support why) { return std::make_unique<none::Session>(std::move(why)); }
}
