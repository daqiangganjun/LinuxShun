#include "Interrupt.h"
#include "Result.h"
#include <thread>
#include <mutex>
#include <atomic>
namespace ws::cli::interrupt {
namespace {
std::mutex guard;
std::function<void()> action;
std::atomic_bool interrupted;
std::jthread watcher;
int event = -1;
void signalReceived(int)
{
    const auto saved=errno;
    // 主线程可能在写 stdout，取消线程也可能正等宿主。兜底不能依赖这两条线程。
    if (!interrupted.exchange(true)) ::alarm(2);
    eventfd_write(event,1);
    errno=saved;
}
}
void install()
{
    event=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    static_assert(std::atomic_bool::is_always_lock_free);
    signal(SIGPIPE,SIG_IGN);
    signal(SIGALRM,[](int){ ::_exit(static_cast<int>(Exit::Interrupted)); });
    signal(SIGINT,signalReceived);
    signal(SIGTERM,signalReceived);
    watcher=std::jthread([](std::stop_token stop) {
        pollfd p{event,POLLIN,0};
        while (!stop.stop_requested() && !interrupted) poll(&p,1,100);
        while (interrupted && !stop.stop_requested()) {
            {
                std::lock_guard lock(guard);
                if (action) action();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
}
bool requested() noexcept { return interrupted; }
bool sleep(DWORD ms)
{
    pollfd p{event,POLLIN,0};
    if (!interrupted) poll(&p,1,int(ms));
    return !interrupted;
}
void setAction(std::function<void()> f) { std::lock_guard lock(guard); action=std::move(f); }
void clearAction() { setAction({}); }
void finished() noexcept
{
    watcher.request_stop();
    eventfd_write(event,1);
    watcher.join();
    signal(SIGINT,SIG_DFL);
    signal(SIGTERM,SIG_DFL);
    ::alarm(0);
    ::close(event);
}
}
