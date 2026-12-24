    check.target = m_local->tree->target(link);
#include "index/shared/Links_NoTarget.inc"
        check.error = errno;
#include "index/shared/Links_CheckTarget.inc"
    if (!m_local->tree->acceptLink(std::wstring(link), target)) {
        check.verdict = target == L"/" ? LinkVerdict::WholeDisk : LinkVerdict::Loop;
        return check;
    }
#include "index/shared/Links_UncTarget.inc"
    check.verdict = LinkVerdict::Wanted;
#include "index/shared/Links_PruneUnwanted.inc"
#include "index/shared/Links_PruneGone.inc"
    QJsonObject out {{u"result"_s, verdictName(check.verdict)}};
#include "index/shared/Links_LinkError.inc"
#include "index/shared/Links_TakeLinks.inc"
    std::map<std::wstring, std::wstring> destinations;
#include "index/shared/Links_CheckLinkResults.inc"
        if (check.verdict == LinkVerdict::Wanted) {
            wanted.push_back(link);
            destinations[link] = check.target;
        }
#include "index/shared/Links_LinksOnRoot.inc"
        return std::ranges::any_of(read, [&](const auto& root) { return posix::under(link, root); });
#include "index/shared/Links_LimitAndMerge.inc"
        if (next == m_autoLinks && destinations.empty())
#include "index/shared/Links_SaveLinks.inc"
    {
        std::unique_lock guard(m_local->tree->mutex);
        auto& paths = m_local->tree->links;
        std::erase_if(paths, [&](const auto& p) { return !contains(m_autoLinks, p.first); });
        added.clear();
        for (const auto& link : m_autoLinks) {
            if (auto it = destinations.find(link); it != destinations.end()) {
                paths[link] = it->second;
                added.push_back(link);
            }
        }
    }
    if (walkNow && !added.empty()) {
        std::vector<std::wstring> nested;
        if (walkFolders(stop, *m_index.load(), *crawler, std::move(added), false, &nested) && !nested.empty())
            takeLinks(stop, {}, nested, true);
    }
#include "index/shared/Links_FinishLinks.inc"
