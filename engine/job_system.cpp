#include "job_system.hpp"

namespace cubestead::engine {
namespace {

[[nodiscard]] std::size_t default_thread_count(std::size_t requested) noexcept {
    if (requested == 0u) {
        requested = std::thread::hardware_concurrency();
    }
    if (requested == 0u) {
        requested = 4u;
    }
    // Cap absurd requests (each thread is a real OS thread + stack).
    return requested > 32u ? 32u : requested;
}

}  // namespace

JobSystem::JobSystem(std::size_t thread_count) {
    const std::size_t count = default_thread_count(thread_count);
    workers_.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    work_cv_.notify_all();
    for (std::thread& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void JobSystem::wait_idle() {
    std::unique_lock<std::mutex> lock(mutex_);
    idle_cv_.wait(lock, [this]() { return pending_ == 0u; });
}

void JobSystem::worker_loop() {
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            work_cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                return;  // stopping_ set and queue drained
            }
            task = std::move(queue_.front());
            queue_.pop();
        }

        task();  // packaged_task captures any exception into its future

        {
            std::lock_guard<std::mutex> lock(mutex_);
            --pending_;
            if (pending_ == 0u) {
                idle_cv_.notify_all();
            }
        }
    }
}

}  // namespace cubestead::engine
