#include "Interrupt.h"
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
    interrupted=true;
    eventfd_write(event,1);
    errno=saved;
}
}
void install()
{
    event=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    signal(SIGPIPE,SIG_IGN);
    signal(SIGINT,signalReceived);
    signal(SIGTERM,signalReceived);
    watcher=std::jthread([](std::stop_token stop) {
        pollfd p{event,POLLIN,0};
        while (!stop.stop_requested() && !interrupted) poll(&p,1,100);
        std::lock_guard lock(guard);
        if (interrupted && action) action();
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
    ::close(event);
}
}
