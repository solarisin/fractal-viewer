#include "cpu/ThreadPool.h"

namespace fv::cpu {

ThreadPool::ThreadPool(unsigned threads) {
    if (threads < 1) threads = 1;
    for (unsigned i = 1; i < threads; ++i) workers_.emplace_back([this] { workerLoop(); });
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : workers_) t.join();
}

void ThreadPool::workerLoop() {
    unsigned long long seen = 0;
    for (;;) {
        std::shared_ptr<Job> job;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [&] { return stop_ || generation_ != seen; });
            if (stop_) return;
            seen = generation_;
            job = job_;
        }
        if (job) runItems(*job);
    }
}

void ThreadPool::runItems(Job& job) {
    for (;;) {
        int i = job.next.fetch_add(1, std::memory_order_relaxed);
        if (i >= job.count) return;
        (*job.fn)(i);
        if (job.done.fetch_add(1, std::memory_order_acq_rel) + 1 == job.count) {
            std::lock_guard lock(mutex_);
            finished_.notify_all();
        }
    }
}

void ThreadPool::parallelFor(int count, const std::function<void(int)>& fn) {
    if (count <= 0) return;
    auto job = std::make_shared<Job>();
    job->fn = &fn;
    job->count = count;
    {
        std::lock_guard lock(mutex_);
        job_ = job;
        ++generation_;
    }
    wake_.notify_all();
    runItems(*job);
    std::unique_lock lock(mutex_);
    finished_.wait(lock, [&] { return job->done.load(std::memory_order_acquire) == count; });
    job_.reset();
}

} // namespace fv::cpu
