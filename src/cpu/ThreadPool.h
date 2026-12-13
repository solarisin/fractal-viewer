#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace fv::cpu {

// Persistent workers that execute parallelFor jobs; the caller thread helps too.
class ThreadPool {
public:
    explicit ThreadPool(unsigned threads = std::thread::hardware_concurrency());
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    unsigned size() const { return static_cast<unsigned>(workers_.size()) + 1; }

    // Runs fn(i) for i in [0, count), blocking until all are done.
    void parallelFor(int count, const std::function<void(int)>& fn);

private:
    struct Job {
        const std::function<void(int)>* fn;
        int count;
        std::atomic<int> next{0};
        std::atomic<int> done{0};
    };

    void workerLoop();
    void runItems(Job& job);

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable finished_;
    std::shared_ptr<Job> job_;
    unsigned long long generation_ = 0;
    bool stop_ = false;
};

} // namespace fv::cpu
