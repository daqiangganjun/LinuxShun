    m_set = true;
    const auto coveredBy = [](const std::wstring& child, const std::wstring& parent) {
        if (child == parent) return true;
        if (!posix::under(child, parent)) return false;
        // 显式选择的链接有自己的目标和监听，不能折叠进外层根。
        return posix::bounded([child] {
            struct stat st {};
            return !::lstat(posix::native(child), &st) && !S_ISLNK(st.st_mode);
        }, {}, 100ms, posix::ioLane(child)).value_or(false);
    };
    for (auto path : folders.value_or(std::vector{QDir::homePath().toStdWString()})) {
        path = QDir::cleanPath(QString::fromStdWString(path)).toStdWString();
        if (!path.starts_with(L'/') || std::ranges::any_of(m_all, [&](const auto& p) { return coveredBy(path, p); })) continue;
        std::erase_if(m_all, [&](const auto& p) { return coveredBy(p, path); });
        m_all.push_back(std::move(path));
    }
    for (const auto& path : m_all)
        m_volumes.push_back({path, false, {path}});
