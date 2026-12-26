#include "../none/Stubs.h"

namespace ws::desktop {
std::unique_ptr<FileManager> makeDolphin();
// 从专用到通用排列。
std::vector<Candidate<FileManager>> FileManager::candidates() { return {{"dolphin", [] { return makeDolphin(); }}}; }
std::unique_ptr<FileManager> FileManager::none(Support why) { return std::make_unique<none::FileManager>(std::move(why)); }
}
