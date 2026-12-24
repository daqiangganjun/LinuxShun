#pragma once
#include "Crawler.h"
#include "PosixPath.h"
#include "BoundedIo.h"
#include <map>
#include <shared_mutex>
#include <sys/resource.h>

namespace ws {
inline constexpr unsigned long FILE_ATTRIBUTE_DIRECTORY = 16, FILE_ATTRIBUTE_REPARSE_POINT = 1024;
inline constexpr unsigned long FILE_ATTRIBUTE_HIDDEN = 2, FILE_ATTRIBUTE_OFFLINE = 4096, FILE_ATTRIBUTE_SYSTEM = 4;
inline constexpr unsigned long FILE_ATTRIBUTE_RECALL_ON_OPEN = 0x40000, FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS = 0x400000;
inline constexpr unsigned long INVALID_FILE_ATTRIBUTES = 0xffffffff;
inline constexpr unsigned DRIVE_FIXED = 3, DRIVE_REMOVABLE = 2;
constexpr bool IsReparseTagNameSurrogate(unsigned long tag) { return tag & 0x20000000; }

namespace posix {
struct Mounts {
    struct Entry { std::wstring path; std::string type; bool skip; };
    std::vector<Entry> mounts;
    explicit Mounts(QByteArray input = {});
    bool blocked(std::wstring_view path, std::wstring_view explicitRoot = {}) const;
};
struct Tree {
    mutable std::shared_mutex mutex;
    std::map<std::wstring, std::wstring> roots, links;
    std::atomic<std::weak_ptr<ChangeWatcher>> watcher;
    std::atomic<std::shared_ptr<const Mounts>> mounts {std::make_shared<Mounts>()};
    std::wstring real(std::wstring_view path, bool includeLast = true) const;
    bool bindRoot(const std::wstring& path);
    bool allowed(std::wstring_view path, std::wstring_view disk) const;
    void forget(const std::wstring& path);
    bool acceptLink(const std::wstring& alias, const std::wstring& target);
    void select(const std::vector<std::wstring>& paths);
    void watchExisting(const FileIndex& index, std::stop_token stop);
    std::wstring target(std::wstring_view path) const;
};
bool list(const Crawler& crawler, const Crawler::Root& root, DirListing& out, std::stop_token stop = {});
PathProbe probe(const Crawler& crawler, const std::wstring& path);
std::wstring canonical(std::wstring_view path, bool followLast);
std::vector<std::wstring> rootRoute(const std::wstring& path);
std::string raw(std::wstring_view name);
}
}
