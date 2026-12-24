    m_set = true;
    for (auto path : folders.value_or(std::vector{QDir::homePath().toStdWString()})) {
        path = QDir::cleanPath(QString::fromStdWString(path)).toStdWString();
        if (!path.starts_with(L'/') || std::ranges::any_of(m_all, [&](const auto& p) { return posix::under(path, p); })) continue;
        std::erase_if(m_all, [&](const auto& p) { return posix::under(p, path); });
        m_all.push_back(std::move(path));
    }
    for (const auto& path : m_all)
        m_volumes.push_back({path, false, {path}});
