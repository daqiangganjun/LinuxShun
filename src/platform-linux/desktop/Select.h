#pragma once
// 按能力取后端：首次使用才探测，进程内缓存。候选表在 candidates/<能力>.cpp。
// 调试变量：LINUXSHUN_BACKEND=hotkeys:portal,grab:none 逐项强制；LINUXSHUN_DESKTOP=none 全部换成 none。
// 强制的后端不可用时如实报告，不回退到别的后端。
#include "Backend.h"

#include <QByteArray>

#include <mutex>

namespace ws::desktop {
namespace detail {
QByteArray forced(const char* id); // 空为自动选择
Support disabled();
Support unknownBackend(const QByteArray& name);
Support notMigrated(); // 候选表还是空的能力
std::recursive_mutex& mutex();
void adopt(QObject* backend); // 移到界面线程
void chose(const char* id, const char* name);

template<class T> std::unique_ptr<T>& slot()
{
    static auto* held = new std::unique_ptr<T>; // 不析构：退出时静态对象的顺序不可控
    return *held;
}

template<class T> std::unique_ptr<T> choose()
{
    const auto list = T::candidates();
    const auto want = forced(T::kId);
    if (want == "none") return T::none(disabled());
    if (!want.isEmpty()) {
        for (const auto& candidate : list)
            if (want == candidate.name) return candidate.make();
        return T::none(unknownBackend(want));
    }
    Support why = notMigrated();
    bool first = true;
    for (const auto& candidate : list) {
        auto backend = candidate.make();
        if (backend->support().state != State::Unsupported) return backend;
        if (std::exchange(first, false)) why = backend->support();
    }
    return T::none(why);
}
}

// 任意线程可调；对象归界面线程所有。
template<class T> T& get()
{
    const std::lock_guard lock(detail::mutex());
    auto& held = detail::slot<T>();
    if (!held) {
        held = detail::choose<T>();
        detail::adopt(held.get());
        detail::chose(T::kId, held->name());
    }
    return *held;
}

// 本进程已经选定的后端，格式同 LINUXSHUN_BACKEND。主程序启动官方插件时传下去，保证各进程一致。
QByteArray selection();

// 测试替身。须在使用者连接信号之前调用；传空指针恢复自动选择。
template<class T> void inject(std::unique_ptr<T> backend)
{
    const std::lock_guard lock(detail::mutex());
    detail::slot<T>() = std::move(backend);
}
}
