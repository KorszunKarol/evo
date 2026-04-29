#include "evolution/sim/job_system.h"

#include <algorithm>
#include <chrono>

namespace evolution::sim {

JobSystem::JobSystem(JobSystemConfig config) {
    if (config.serial_mode) {
        worker_count_ = 0;
        return;
    }

    const auto hardware = std::thread::hardware_concurrency();
    worker_count_ = config.worker_count != 0
                        ? config.worker_count
                        : (hardware > 1 ? static_cast<std::uint32_t>(hardware - 1) : 1U);
    workers_.reserve(worker_count_);
    for (std::uint32_t i = 0; i < worker_count_; ++i) {
        workers_.emplace_back([this] { worker_loop(); });
    }
}

JobSystem::~JobSystem() {
    shutdown();
}

JobSystemStats JobSystem::stats() const noexcept {
    return JobSystemStats{
        .worker_count = worker_count_,
        .parallel_for_jobs = parallel_for_jobs_.load(std::memory_order_relaxed),
        .parallel_for_chunks = parallel_for_chunks_.load(std::memory_order_relaxed),
        .parallel_for_items = parallel_for_items_.load(std::memory_order_relaxed),
        .main_thread_wait_ns = main_thread_wait_ns_.load(std::memory_order_relaxed),
        .worker_busy_ns = worker_busy_ns_.load(std::memory_order_relaxed),
        .worker_idle_ns = worker_idle_ns_.load(std::memory_order_relaxed),
        .queue_depth_max = queue_depth_max_.load(std::memory_order_relaxed),
    };
}

void JobSystem::enqueue(std::function<void()> job) {
    std::uint64_t depth = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        jobs_.push_back(std::move(job));
        depth = jobs_.size();
    }
    update_queue_depth_max(depth);
    cv_.notify_one();
}

void JobSystem::worker_loop() {
    using Clock = std::chrono::steady_clock;
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const auto idle_start = Clock::now();
            cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
            const auto idle_end = Clock::now();
            worker_idle_ns_.fetch_add(
                static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(idle_end - idle_start).count()),
                std::memory_order_relaxed);
            if (stopping_ && jobs_.empty()) {
                return;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        in_worker_ = true;
        const auto busy_start = Clock::now();
        job();
        const auto busy_end = Clock::now();
        worker_busy_ns_.fetch_add(
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(busy_end - busy_start).count()),
            std::memory_order_relaxed);
        in_worker_ = false;
    }
}

void JobSystem::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }
    cv_.notify_all();
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
}

void JobSystem::update_queue_depth_max(std::uint64_t depth) noexcept {
    auto current = queue_depth_max_.load(std::memory_order_relaxed);
    while (depth > current &&
           !queue_depth_max_.compare_exchange_weak(
               current, depth, std::memory_order_relaxed, std::memory_order_relaxed)) {
    }
}

}  // namespace evolution::sim
