#include "Selection.h"

#include <utility>

namespace gestures {

SelectionReader::SelectionReader(Read read)
    : m_read(std::move(read))
    , m_thread([this] { run(); })
{
}

SelectionReader::~SelectionReader()
#ifdef __linux__
{
    stop();
}
void SelectionReader::stop()
#endif
{
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_one();
    if (m_thread.joinable())
        m_thread.join();
}

void SelectionReader::ask(HWND root, std::function<void(Selected)> answer, bool copy)
{
    {
        std::lock_guard lock(m_mutex);
#ifdef __linux__
        if (m_quit) return;
#endif
        m_root = root;
        m_copy = copy;
        m_answer = std::move(answer);
    }
    m_wake.notify_one();
}

void SelectionReader::run()
{
    for (;;) {
        HWND root = nullptr;
        bool copy = false;
        std::function<void(Selected)> answer;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_quit || m_answer; });
            if (m_quit)
                break;
            root = m_root;
            copy = m_copy;
            answer = std::exchange(m_answer, nullptr);
        }
#ifdef _WIN32
        answer(m_read ? m_read(root, copy) : Selected {});
#else
        try {
            auto result=m_read?m_read(root,copy):Selected{};
            {
                std::lock_guard lock(m_mutex);
                if (m_quit) break;
            }
            answer(std::move(result));
        } catch (...) { std::fprintf(stderr,"Gesture selection reader failed\n"); }
#endif
    }
}

} // namespace gestures
