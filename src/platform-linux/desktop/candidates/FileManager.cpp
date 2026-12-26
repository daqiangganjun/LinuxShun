#include "../none/Stubs.h"

namespace ws::desktop {
// 第 9 步登记 dolphin。从专用到通用排列。
std::vector<Candidate<FileManager>> FileManager::candidates() { return {}; }
std::unique_ptr<FileManager> FileManager::none(Support why) { return std::make_unique<none::FileManager>(std::move(why)); }
}
