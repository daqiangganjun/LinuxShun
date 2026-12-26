#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<FileManager> makeDolphin();
std::unique_ptr<FileManager> makeNautilus();
// 从专用到通用排列。
std::vector<Candidate<FileManager>> FileManager::candidates()
{
    std::vector<Candidate<FileManager>> list {{"dolphin", [] { return makeDolphin(); }}, {"nautilus", [] { return makeNautilus(); }}};
    // 两个都装了时用当前桌面自带的那个。
    if (qgetenv("XDG_CURRENT_DESKTOP").split(':').contains("GNOME")) std::swap(list[0], list[1]);
    return list;
}
std::unique_ptr<FileManager> FileManager::none(Support why) { return std::make_unique<none::FileManager>(std::move(why)); }
}
