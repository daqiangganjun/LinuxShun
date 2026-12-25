#pragma once
#include <chrono>
#include <functional>
#include <future>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace ws::posix {
// 阻塞中的系统调用可能无法取消。任务只拥有值和独立的描述符，超时后不能再接触调用者。
// lane 为网络挂载点，空为本机磁盘。各用各的线程，一台失联的服务器不影响别处。
bool enqueueIo(std::function<void()> task, const std::wstring& lane = {});
std::wstring ioLane(std::wstring_view path);
bool ioStuck(std::wstring_view path); // 这个网络挂载的线程都卡住了，新的访问会立即失败
template<class F>
auto bounded(F task, const std::function<bool()>& cancelled = {},
    std::chrono::milliseconds budget = std::chrono::seconds(4), const std::wstring& lane = {}) -> std::optional<std::invoke_result_t<F>>
{
    using namespace std::chrono_literals;
    if (cancelled && cancelled()) return {};
    auto job = std::make_shared<std::packaged_task<std::invoke_result_t<F>()>>(std::move(task));
    auto result = job->get_future();
    const auto until = std::chrono::steady_clock::now() + budget;
    if (!enqueueIo([job, until] { if (std::chrono::steady_clock::now() < until) (*job)(); }, lane))
        return {};
    while (result.wait_for(50ms) != std::future_status::ready)
        if ((cancelled && cancelled()) || std::chrono::steady_clock::now() >= until)
            return {};
    try { return result.get(); }
    catch (const std::exception&) { return {}; }
}
}
