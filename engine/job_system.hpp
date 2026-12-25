#pragma once

// A minimal thread-pool job system.
//
// Workers only ever run plain C++ callables supplied by the caller. This
// class knows nothing about raylib or the GPU: jobs that build vertex data
// return plain data through the future, and the main thread uploads it.
// That keeps the "only the main thread calls raylib graphics" rule intact
// while terrain generation and meshing run in parallel (M2+).
//
// Lifetime: the destructor flags shutdown, drains queued jobs, and joins
// every worker, so no thread can touch caller state after destruction.
// Submitting after destruction has begun is a programming error (the owner
// is going away), as with most thread pools.

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace cubestead::engine {

class JobSystem {
public:
    // thread_count == 0 selects a default based on hardware_concurrency().
    explicit JobSystem(std::size_t thread_count = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;
    JobSystem(JobSystem&&) = delete;
    JobSystem& operator=(JobSystem&&) = delete;

    // Queues `fn` for execution on a worker and returns a future for its
    // result. Exceptions thrown by `fn` are captured into the future.
    template <typename Fn>
    [[nodiscard]] auto submit(Fn&& fn) -> std::future<std::invoke_result_t<std::decay_t<Fn>>> {
        using Result = std::invoke_result_t<std::decay_t<Fn>>;
        auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<Fn>(fn));
        std::future<Result> future = task->get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.emplace([task]() { (*task)(); });
            ++pending_;
        }
        work_cv_.notify_one();
        return future;
    }

    // Blocks until every submitted job has finished.
    void wait_idle();

    [[nodiscard]] std::size_t thread_count() const noexcept { return workers_.size(); }

    // Jobs queued or currently running.
    [[nodiscard]] std::size_t pending_count() {
        std::lock_guard<std::mutex> lock(mutex_);
        return pending_;
    }

private:
    void worker_loop();

    std::vector<std::thread> workers_;

    mutable std::mutex mutex_;
    std::condition_variable work_cv_;
    std::condition_variable idle_cv_;
    std::queue<std::function<void()>> queue_;
    std::size_t pending_ = 0;
    bool stopping_ = false;
};

}  // namespace cubestead::engine
