#include "HiddenFolders.h"
#ifdef __linux__
#include "PosixPath.h"
#endif

#include "Win32Util.h"
#include "Wtf8.h"

#include <algorithm>

namespace ws {

namespace {

std::wstring_view lastPart(std::wstring_view rule)
{
#ifdef _WIN32
    const std::size_t slash = rule.find_last_of(L'\\');
#else
    const std::size_t slash = rule.find_last_of(L'/');
#endif
    return slash == std::wstring_view::npos ? rule : rule.substr(slash + 1);
}

} // namespace

HiddenFolders::HiddenFolders(CrawlRules rules)
    : m_rules([&] {
        CrawlRules excluded;
        excluded.excludedPaths = std::move(rules.excludedPaths);
        excluded.excludedNames = std::move(rules.excludedNames);
        return excluded;
    }())
{
    for (const auto* list : {&m_rules.rules().excludedPaths, &m_rules.rules().excludedNames}) {
        for (const std::wstring& rule : *list) {
            const std::wstring_view last = lastPart(rule);
            if (!last.empty()
                && std::ranges::none_of(m_lastNames, [&](const std::wstring& n) { return win32::equalsIgnoreCase(n, last); }))
                m_lastNames.emplace_back(last);
        }
    }
}

bool HiddenFolders::mayBeNamed(std::string_view name) const
{
    std::u16string wide;
#ifdef _WIN32
    wtf8::decodeAppend(wide, name);
#else
    posix::appendName(wide, name);
#endif
    return std::ranges::any_of(m_lastNames, [&](const std::wstring& n) { return win32::equalsIgnoreCase(n, wtf8::wview(wide)); });
}

bool HiddenFolders::ruleFor(const FileIndex& index, EntryId folder) const
{
    // A root is named by its path ("C:", "\\nas\docs").
    const bool root = index.scan(folder).parent == kNoEntry;
    if (!root && !mayBeNamed(index.name(folder)))
        return false;
    std::wstring path = index.wpath(folder);
#ifdef _WIN32
    if (path.size() > 2 && path.back() == L'\\')
        path.pop_back(); // a root alone: "C:\"
    return m_rules.isExcludedDir(path, root ? std::wstring_view(path) : lastPart(path));
#else
    return root ? m_rules.isExcludedPath(path) : m_rules.isExcludedDir(path, lastPart(path));
#endif
}

bool HiddenFolders::folderHidden(const FileIndex& index, EntryId folder, Memo& memo) const
{
    if (memo.m_slots.empty())
        memo.m_slots.resize(Memo::kSlots);
    const auto slotOf = [&](EntryId id) -> Memo::Slot& { return memo.m_slots[id % Memo::kSlots]; };
    // Up to a folder known already (or the top), then down again, noting each.
    std::array<EntryId, 64> chain;
    std::size_t length = 0;
    bool hidden = false;
    EntryId cur = folder;
    for (; cur != kNoEntry; cur = index.scan(cur).parent) {
        if (const Memo::Slot& slot = slotOf(cur); slot.folder == cur) {
            hidden = slot.hidden;
            break;
        }
        if (length == chain.size()) { // that deep: the rest on its own
            hidden = folderHidden(index, cur, memo);
            break;
        }
        chain[length++] = cur;
    }
    while (length > 0) {
        const EntryId id = chain[--length];
        hidden = hidden || ruleFor(index, id);
        slotOf(id) = {id, hidden};
    }
    return hidden;
}

bool HiddenFolders::hides(const FileIndex& index, const EntryScan& entry, Memo& memo) const
{
    if (entry.isDir()) {
        const std::string_view name = index.name(entry);
        if (entry.parent == kNoEntry) {
            std::u16string wide;
#ifdef _WIN32
            wtf8::decodeAppend(wide, name);
#else
            posix::appendName(wide, name);
#endif
#ifdef _WIN32
            return m_rules.isExcludedDir(wtf8::wview(wide), wtf8::wview(wide));
#else
            return m_rules.isExcludedPath(wtf8::wview(wide));
#endif
        }
        if (mayBeNamed(name)) {
            std::wstring path = index.wpath(entry.parent);
#ifdef _WIN32
            if (!path.empty() && path.back() != L'\\')
                path.push_back(L'\\');
#else
            if (!path.ends_with(L'/'))
                path.push_back(L'/');
#endif
            const std::size_t start = path.size();
            std::u16string wide;
#ifdef _WIN32
            wtf8::decodeAppend(wide, name);
#else
            posix::appendName(wide, name);
#endif
            path.append(wtf8::wview(wide));
            if (m_rules.isExcludedDir(path, std::wstring_view(path).substr(start)))
                return true;
        }
    }
    return entry.parent != kNoEntry && folderHidden(index, entry.parent, memo);
}

} // namespace ws
