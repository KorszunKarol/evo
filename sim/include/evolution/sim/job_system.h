#pragma once

#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <type_traits>
#include <vector>

namespace evolution::sim {

struct JobSystemConfig {
    std::uint32_t worker_count{0};
    bool deterministic_parallel{true};
    bool serial_mode{false};
};

struct JobSystemStats {
    std::uint32_t worker_count{0};
    std::uint64_t parallel_for_jobs{0};
    std::uint64_t parallel_for_chunks{0};
    std::uint64_t parallel_for_items{0};
    std::uint64_t main_thread_wait_ns{0};
    std::uint64_t caller_wait_ns{0};
    std::uint64_t caller_busy_ns{0};
    std::uint64_t worker_busy_ns{0};
    std::uint64_t worker_idle_ns{0};
    std::uint64_t queue_depth_max{0};
    std::uint64_t worker_busy_min_ns{0};
    std::uint64_t worker_busy_max_ns{0};
    std::uint64_t worker_idle_min_ns{0};
    std::uint64_t worker_idle_max_ns{0};
};

class JobSystem {
public:
    explicit JobSystem(JobSystemConfig config = {});
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    [[nodiscard]] std::uint32_t worker_count() const noexcept { return worker_count_; }
    [[nodiscard]] JobSystemStats stats() const noexcept;

    template <typename Fn>
    void parallel_for(std::size_t count, std::size_t grain_size, Fn&& fn) {
        if (count == 0) {
            return;
        }
        const std::size_t grain = grain_size == 0 ? 1 : grain_size;
        const std::size_t chunk_count = (count + grain - 1) / grain;
        parallel_for_chunks(chunk_count, [&](std::size_t chunk_index) {
            const std::size_t begin = chunk_index * grain;
            const std::size_t end = std::min(begin + grain, count);
            for (std::size_t i = begin; i < end; ++i) {
                fn(i);
            }
        });
        parallel_for_jobs_.fetch_add(1, std::memory_order_relaxed);
        parallel_for_chunks_.fetch_add(chunk_count, std::memory_order_relaxed);
        parallel_for_items_.fetch_add(count, std::memory_order_relaxed);
    }

    template <typename Fn>
    void parallel_for_chunks(std::size_t chunk_count, Fn&& fn) {
        if (chunk_count == 0) {
            return;
        }
        if (worker_count_ == 0 || chunk_count == 1 || in_worker_) {
            for (std::size_t chunk = 0; chunk < chunk_count; ++chunk) {
                fn(chunk);
            }
            return;
        }

        std::atomic<std::size_t> remaining{chunk_count};
        std::atomic<bool> abort_requested{false};
        std::mutex done_mutex;
        std::condition_variable done_cv;
        std::exception_ptr first_exception;

        {
            std::lock_guard<std::mutex> queue_lock(mutex_);
            for (std::size_t chunk = 0; chunk < chunk_count; ++chunk) {
                jobs_.push_back([&, chunk] {
                try {
                    if (!abort_requested.load(std::memory_order_acquire)) {
                        fn(chunk);
                    }
                } catch (...) {
                    abort_requested.store(true, std::memory_order_release);
                    std::lock_guard<std::mutex> lock(done_mutex);
                    if (first_exception == nullptr) {
                        first_exception = std::current_exception();
                    }
                }
                // Publish completion while holding the teardown mutex. The
                // caller also acquires it after its fast-path zero check.
                std::lock_guard<std::mutex> lock(done_mutex);
                if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    done_cv.notify_one();
                }
                });
            }
            update_queue_depth_max(jobs_.size());
        }
        cv_.notify_all();

        const auto wait_start = std::chrono::steady_clock::now();
        // Let the submitting thread participate while workers drain the queue.
        // This removes an otherwise unavoidable idle core and preserves the
        // deterministic chunk/reduction order because chunk ownership does not
        // affect the ordered caller-side reduction.
        while (remaining.load(std::memory_order_acquire) != 0) {
            std::function<void()> local_job;
            {
                std::lock_guard<std::mutex> queue_lock(mutex_);
                if (!jobs_.empty()) {
                    local_job = std::move(jobs_.front());
                    jobs_.pop_front();
                }
            }
            if (local_job) {
                in_worker_ = true;
                const auto busy_start = std::chrono::steady_clock::now();
                try {
                    local_job();
                } catch (...) {
                    const auto busy_end = std::chrono::steady_clock::now();
                    caller_busy_ns_.fetch_add(static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(busy_end - busy_start).count()),
                        std::memory_order_relaxed);
                    in_worker_ = false;
                    throw;
                }
                const auto busy_end = std::chrono::steady_clock::now();
                caller_busy_ns_.fetch_add(static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(busy_end - busy_start).count()),
                    std::memory_order_relaxed);
                in_worker_ = false;
                continue;
            }
            std::unique_lock<std::mutex> lock(done_mutex);
            const auto caller_wait_start = std::chrono::steady_clock::now();
            done_cv.wait_for(lock, std::chrono::microseconds(50), [&] {
                return remaining.load(std::memory_order_acquire) == 0;
            });
            const auto caller_wait_end = std::chrono::steady_clock::now();
            caller_wait_ns_.fetch_add(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(caller_wait_end - caller_wait_start).count()),
                std::memory_order_relaxed);
        }
        // Observing zero alone does not mean the last worker has finished
        // notifying or unlocking. Join that final critical section before
        // destroying any stack-owned completion state (including on rethrow).
        std::lock_guard<std::mutex> completion_lock(done_mutex);
        const auto wait_end = std::chrono::steady_clock::now();
        main_thread_wait_ns_.fetch_add(
            static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(wait_end - wait_start).count()),
            std::memory_order_relaxed);
        if (first_exception != nullptr) {
            std::rethrow_exception(first_exception);
        }
    }

    template <typename T, typename MapFn, typename ReduceFn>
    T parallel_reduce(std::size_t count,
                      std::size_t grain_size,
                      T identity,
                      MapFn&& map,
                      ReduceFn&& reduce) {
        if (count == 0) {
            return identity;
        }
        const std::size_t grain = grain_size == 0 ? 1 : grain_size;
        const std::size_t chunk_count = (count + grain - 1) / grain;
        std::vector<T> chunk_results(chunk_count, identity);

        parallel_for_chunks(chunk_count, [&](std::size_t chunk_index) {
            const std::size_t begin = chunk_index * grain;
            const std::size_t end = std::min(begin + grain, count);
            T local = identity;
            for (std::size_t i = begin; i < end; ++i) {
                local = reduce(std::move(local), map(i));
            }
            chunk_results[chunk_index] = std::move(local);
        });

        T result = identity;
        for (auto& chunk_result : chunk_results) {
            result = reduce(std::move(result), std::move(chunk_result));
        }
        return result;
    }

private:
    struct alignas(64) WorkerCounter {
        std::atomic<std::uint64_t> busy_ns{0};
        std::atomic<std::uint64_t> idle_ns{0};
    };
    void enqueue(std::function<void()> job);
    void worker_loop(std::uint32_t worker_index);
    void shutdown();
    void update_queue_depth_max(std::uint64_t depth) noexcept;

    std::uint32_t worker_count_{0};
    std::vector<std::thread> workers_{};
    std::unique_ptr<WorkerCounter[]> worker_counters_{};
    std::deque<std::function<void()>> jobs_{};
    mutable std::mutex mutex_{};
    std::condition_variable cv_{};
    bool stopping_{false};
    std::atomic<std::uint64_t> parallel_for_jobs_{0};
    std::atomic<std::uint64_t> parallel_for_chunks_{0};
    std::atomic<std::uint64_t> parallel_for_items_{0};
    std::atomic<std::uint64_t> main_thread_wait_ns_{0};
    std::atomic<std::uint64_t> caller_wait_ns_{0};
    std::atomic<std::uint64_t> caller_busy_ns_{0};
    std::atomic<std::uint64_t> worker_busy_ns_{0};
    std::atomic<std::uint64_t> worker_idle_ns_{0};
    std::atomic<std::uint64_t> queue_depth_max_{0};
    inline static thread_local bool in_worker_{false};
};

}  // namespace evolution::sim
