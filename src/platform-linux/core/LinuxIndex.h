#pragma once
#include "IndexService.h"
#include "IndexFolder.h"
#include "StableFile.h"
#include "Scan.h"
#include "Unsupported.h"
#include "../network/Mounted.h"
#include <QTemporaryDir>
#include <map>
#include <set>
#include <QDir>
#include <QDateTime>
#include <dirent.h>
#include <sys/stat.h>
namespace ws::posix {
int storage(const QString& folder);
inline bool same(std::wstring_view a, std::wstring_view b)
{
    return a.starts_with(L'/') || b.starts_with(L'/') ? a == b : win32::equalsIgnoreCase(a,b);
}
}
namespace ws {
// 用户选进索引的已挂载网络目录。断开、无响应或突然变空时停用，条目保留。
struct NetworkFolders {
    enum class Why { Unmounted, Silent, Empty };
    struct Away { Why why; std::chrono::steady_clock::time_point since; };
    std::mutex mutex;
    std::set<std::wstring> roots; // 是网络目录的，包括现在断开的
    std::map<std::wstring, Away> away;
    std::chrono::milliseconds retry {0}; // 下次重试的间隔，0 为没有在等
};
struct IndexService::Local {
    NetworkFolders network;
    std::size_t renames = 0;
    posix::Fd lock;
    std::unique_ptr<QTemporaryDir> scratch;
    std::shared_ptr<posix::Tree> tree = std::make_shared<posix::Tree>();
    std::atomic<bool> stable {false};
    std::atomic<bool> unreadableSnapshot {false};
    std::shared_ptr<Crawler> scanner(const CrawlRules& rules)
    {
        auto result = std::make_shared<Crawler>(rules);
        result->tree = tree;
        return result;
    }
    void attach(FileIndex& index)
    {
        index.resolvePath = [paths = tree](std::wstring_view path) { return paths->real(path); };
    }
};
}
