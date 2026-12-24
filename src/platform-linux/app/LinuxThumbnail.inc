    static auto* pool=[]{
        auto* p=new QThreadPool;
        p->setMaxThreadCount(kWorkers);
        p->setThreadPriority(QThread::LowPriority);
        return p;
    }();
    const auto generation=connection.generation;
    pool->start([this,path,id,px,generation] {
        {
            const std::lock_guard lock(m_mutex);
            if (!m_pending.contains(id) || !m_connection || m_connection->generation!=generation) return;
        }
        auto image=linuxPreviewImage(path,px);
        const std::lock_guard lock(m_mutex);
        if (!m_connection || m_connection->generation!=generation) return;
        m_connection->making.erase(id);
        auto it=m_pending.find(id);
        if (it==m_pending.end() || it->second->generation!=generation) return;
        it->second->result={image.isNull()?Outcome::None:Outcome::Made,std::move(image)};
        it->second->done=true;
        m_changed.notify_all();
    });
    return true;
