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
    // Leave one physical core available for the simulation caller, rendering,
    // telemetry, and the OS. On SMT hardware, logical-thread count is not a
    // useful default for cache-heavy simulation work.
    const auto physical_estimate = hardware >= 4 ? hardware / 2 : hardware;
    const auto recommended = physical_estimate > 1 ? physical_estimate - 1 : 1U;
    worker_count_ = config.worker_count != 0
                        ? config.worker_count
                        : recommended;
    worker_counters_ = std::make_unique<WorkerCounter[]>(worker_count_);
    workers_.reserve(worker_count_);
    for (std::uint32_t i = 0; i < worker_count_; ++i) {
        workers_.emplace_back([this, i] { worker_loop(i); });
    }
}

JobSystem::~JobSystem() {
    shutdown();
}

JobSystemStats JobSystem::stats() const noexcept {
    JobSystemStats result{
        .worker_count = worker_count_,
        .parallel_for_jobs = parallel_for_jobs_.load(std::memory_order_relaxed),
        .parallel_for_chunks = parallel_for_chunks_.load(std::memory_order_relaxed),
        .parallel_for_items = parallel_for_items_.load(std::memory_order_relaxed),
        .main_thread_wait_ns = main_thread_wait_ns_.load(std::memory_order_relaxed),
        .caller_wait_ns = caller_wait_ns_.load(std::memory_order_relaxed),
        .caller_busy_ns = caller_busy_ns_.load(std::memory_order_relaxed),
        .worker_busy_ns = worker_busy_ns_.load(std::memory_order_relaxed),
        .worker_idle_ns = worker_idle_ns_.load(std::memory_order_relaxed),
        .queue_depth_max = queue_depth_max_.load(std::memory_order_relaxed),
    };
    if (worker_count_ != 0U) {
        result.worker_busy_min_ns = result.worker_busy_max_ns = worker_counters_[0].busy_ns.load(std::memory_order_relaxed);
        result.worker_idle_min_ns = result.worker_idle_max_ns = worker_counters_[0].idle_ns.load(std::memory_order_relaxed);
        for (std::uint32_t i = 1; i < worker_count_; ++i) {
            const auto busy = worker_counters_[i].busy_ns.load(std::memory_order_relaxed);
            const auto idle = worker_counters_[i].idle_ns.load(std::memory_order_relaxed);
            result.worker_busy_min_ns = std::min(result.worker_busy_min_ns, busy);
            result.worker_busy_max_ns = std::max(result.worker_busy_max_ns, busy);
            result.worker_idle_min_ns = std::min(result.worker_idle_min_ns, idle);
            result.worker_idle_max_ns = std::max(result.worker_idle_max_ns, idle);
        }
    }
    return result;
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

void JobSystem::worker_loop(std::uint32_t worker_index) {
    using Clock = std::chrono::steady_clock;
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const auto idle_start = Clock::now();
            cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
            const auto idle_end = Clock::now();
            const auto idle_ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(idle_end - idle_start).count());
            worker_idle_ns_.fetch_add(idle_ns, std::memory_order_relaxed);
            worker_counters_[worker_index].idle_ns.fetch_add(idle_ns, std::memory_order_relaxed);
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
        const auto busy_ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(busy_end - busy_start).count());
        worker_busy_ns_.fetch_add(busy_ns, std::memory_order_relaxed);
        worker_counters_[worker_index].busy_ns.fetch_add(busy_ns, std::memory_order_relaxed);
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
