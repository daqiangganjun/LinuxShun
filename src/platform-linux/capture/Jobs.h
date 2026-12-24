#pragma once
#include <QCoreApplication>
#include <QDebug>
#include <QPointer>
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace ws::capture {
inline std::atomic<int> pendingJobs{0};
struct Job {
    Job() { ++pendingJobs; }
    ~Job() { --pendingJobs; }
};

template<class Work>
void background(Work work)
{
    QThreadPool::globalInstance()->start([job = std::make_shared<Job>(), work = std::move(work)]() mutable {
        try { work(); }
        catch (...) { qWarning("Capture background job failed"); }
    });
}

template<class T, class Work, class Done>
void dispatch(T* context, Work work, Done done)
{
    background([self = QPointer<T>(context), job = std::make_shared<Job>(), work = std::move(work), done = std::move(done)]() mutable {
        using Result = std::invoke_result_t<Work>;
        Result result{};
        try { result = work(); }
        catch (...) { qWarning("Capture operation failed"); }
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, job, result = std::move(result), done = std::move(done)]() mutable {
            if (self)
                done(std::move(result));
        }, Qt::QueuedConnection);
    });
}
}
