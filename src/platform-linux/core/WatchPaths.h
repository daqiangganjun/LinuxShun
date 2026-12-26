#pragma once
#include "PosixPath.h"
#include <algorithm>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace ws::posix {
// inotify 监视号与目录路径的对照。路径按目录层级存成一棵树，每个目录只占自己名字的字节数；
// 整棵删除即删子树。同一监视号可对应多个路径（链接、绑定挂载）。
class WatchPaths {
public:
    std::size_t size() const { return m_watched; }
    bool has(int wd) const { return m_heads.contains(wd); }
    int find(std::wstring_view path) const
    {
        const auto node = locate(path);
        return node == none ? -1 : m_nodes[node].wd;
    }
    // path 原先没有监视号，或就是 wd（换号时调用方先 erase）。
    void add(std::wstring_view path, int wd)
    {
        std::uint32_t node = 0;
        forParts(path, [&](std::string_view name) {
            auto at = lower(node, name);
            if (at == m_nodes[node].kids.end() || m_nodes[*at].name != name) {
                const auto offset = at - m_nodes[node].kids.begin();
                const auto made = allocate(node, name);
                auto& kids = m_nodes[node].kids;
                kids.insert(kids.begin() + offset, made);
                node = made;
            } else node = *at;
            return true;
        });
        if (m_nodes[node].wd >= 0) return;
        const auto [head, first] = m_heads.try_emplace(wd, node);
        if (!first) {
            m_nodes[node].nextAlias = head->second;
            head->second = node;
        }
        m_nodes[node].wd = wd;
        ++m_watched;
    }
    std::vector<std::wstring> paths(int wd) const
    {
        std::vector<std::wstring> out;
        if (const auto head = m_heads.find(wd); head != m_heads.end())
            for (auto node = head->second; node != none; node = m_nodes[node].nextAlias) out.push_back(path(node));
        std::ranges::sort(out);
        return out;
    }
    // 删掉 path 及其下面的全部路径；某个监视号没有路径了就交给 release。
    template <typename F> void erase(std::wstring_view path, F&& release)
    {
        const auto top = locate(path);
        if (top == none) return;
        std::vector<std::uint32_t> todo {top};
        for (std::size_t i = 0; i < todo.size(); ++i)
            todo.insert(todo.end(), m_nodes[todo[i]].kids.begin(), m_nodes[todo[i]].kids.end());
        for (const auto node : todo)
            if (const int wd = m_nodes[node].wd; wd >= 0 && unlink(node)) release(wd);
        m_nodes[top].kids = {};
        for (std::size_t i = todo.size(); i-- > 1;) free(todo[i]);
        prune(top);
    }
    // 内核已经撤掉这个监视。
    void drop(int wd)
    {
        const auto head = m_heads.find(wd);
        if (head == m_heads.end()) return;
        std::vector<std::uint32_t> gone;
        for (auto node = head->second; node != none; node = m_nodes[node].nextAlias) gone.push_back(node);
        m_heads.erase(head);
        for (const auto node : gone) {
            m_nodes[node].wd = -1;
            m_nodes[node].nextAlias = none;
            --m_watched;
        }
        // 先清完监视号再收节点：同一监视号的两个路径可能一个在另一个下面。
        for (const auto node : gone) prune(node);
    }

private:
    static constexpr std::uint32_t none = 0xFFFFFFFFu;
    struct Node {
        std::string name;
        std::vector<std::uint32_t> kids; // 按名字排序
        std::uint32_t parent = none, nextAlias = none;
        int wd = -1;
        bool used = true;
    };
    template <typename F> static bool forParts(std::wstring_view path, F&& use)
    {
        const auto bytes = native(path);
        const std::string_view whole(bytes.constData(), std::size_t(bytes.size()));
        for (std::size_t at = 0; at < whole.size();) {
            const auto end = std::min(whole.find('/', at), whole.size());
            if (end > at && !use(whole.substr(at, end - at))) return false;
            at = end + 1;
        }
        return true;
    }
    std::vector<std::uint32_t>::const_iterator lower(std::uint32_t node, std::string_view name) const
    {
        return std::ranges::lower_bound(m_nodes[node].kids, name, {}, [this](std::uint32_t kid) -> std::string_view { return m_nodes[kid].name; });
    }
    std::uint32_t locate(std::wstring_view path) const
    {
        std::uint32_t node = 0;
        const bool found = forParts(path, [&](std::string_view name) {
            const auto at = lower(node, name);
            if (at == m_nodes[node].kids.end() || m_nodes[*at].name != name) return false;
            node = *at;
            return true;
        });
        return found ? node : none;
    }
    std::wstring path(std::uint32_t node) const
    {
        std::vector<std::uint32_t> up;
        for (; node; node = m_nodes[node].parent) up.push_back(node);
        std::string out;
        for (std::size_t i = up.size(); i-- > 0;) (out += '/') += m_nodes[up[i]].name;
        return out.empty() ? L"/" : text(out).toStdWString();
    }
    std::uint32_t allocate(std::uint32_t parent, std::string_view name)
    {
        std::uint32_t node;
        if (m_free.empty()) {
            node = std::uint32_t(m_nodes.size());
            m_nodes.emplace_back();
        } else {
            node = m_free.back();
            m_free.pop_back();
            m_nodes[node].used = true;
        }
        m_nodes[node].name = name;
        m_nodes[node].parent = parent;
        return node;
    }
    bool unlink(std::uint32_t node)
    {
        const int wd = std::exchange(m_nodes[node].wd, -1);
        --m_watched;
        auto head = m_heads.find(wd);
        if (head->second == node) {
            head->second = m_nodes[node].nextAlias;
        } else {
            auto before = head->second;
            while (m_nodes[before].nextAlias != node) before = m_nodes[before].nextAlias;
            m_nodes[before].nextAlias = m_nodes[node].nextAlias;
        }
        m_nodes[node].nextAlias = none;
        if (head->second != none) return false;
        m_heads.erase(head);
        return true;
    }
    void free(std::uint32_t node)
    {
        m_nodes[node] = {};
        m_nodes[node].used = false;
        m_free.push_back(node);
    }
    // 没有监视也没有下级的节点一路往上收掉。
    void prune(std::uint32_t node)
    {
        while (node && m_nodes[node].used && m_nodes[node].wd < 0 && m_nodes[node].kids.empty()) {
            const auto parent = m_nodes[node].parent;
            auto& kids = m_nodes[parent].kids;
            kids.erase(lower(parent, m_nodes[node].name));
            free(node);
            node = parent;
        }
    }
    std::deque<Node> m_nodes {1};
    std::vector<std::uint32_t> m_free;
    std::unordered_map<int, std::uint32_t> m_heads;
    std::size_t m_watched = 0;
};
}
