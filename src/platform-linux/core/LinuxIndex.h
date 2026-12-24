#pragma once
#include "IndexService.h"
#include "IndexFolder.h"
#include "StableFile.h"
#include "Scan.h"
#include "Unsupported.h"
#include <QTemporaryDir>
#include <QDir>
#include <QDateTime>
#include <sys/stat.h>
namespace ws::posix {
int storage(const QString& folder);
inline bool same(std::wstring_view a, std::wstring_view b)
{
    return a.starts_with(L'/') || b.starts_with(L'/') ? a == b : win32::equalsIgnoreCase(a,b);
}
}
namespace ws {
struct IndexService::Local {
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
