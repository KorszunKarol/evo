#include <chrono>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/sim/job_system.h"

namespace evolution::sim {
namespace {

TEST(JobSystem, ParallelForVisitsEveryItemExactlyOnce) {
    JobSystem jobs(JobSystemConfig{.worker_count = 2});
    std::vector<int> visits(257, 0);

    jobs.parallel_for(visits.size(), 17, [&](std::size_t i) {
        visits[i] += 1;
    });

    for (const int visit_count : visits) {
        EXPECT_EQ(visit_count, 1);
    }
    const auto stats = jobs.stats();
    EXPECT_EQ(stats.worker_count, 2U);
    EXPECT_EQ(stats.parallel_for_jobs, 1U);
    EXPECT_EQ(stats.parallel_for_items, visits.size());
    EXPECT_GT(stats.parallel_for_chunks, 0U);
}

TEST(JobSystem, ParallelReduceMergesInDeterministicChunkOrder) {
    JobSystem jobs(JobSystemConfig{.worker_count = 3});

    const int sum = jobs.parallel_reduce<int>(
        100,
        7,
        0,
        [](std::size_t i) { return static_cast<int>(i + 1); },
        [](int lhs, int rhs) { return lhs + rhs; });

    EXPECT_EQ(sum, 5050);
}

TEST(JobSystem, SerialModeUsesNoWorkersButRunsAllItems) {
    JobSystem jobs(JobSystemConfig{.serial_mode = true});
    std::vector<int> visits(31, 0);

    jobs.parallel_for(visits.size(), 5, [&](std::size_t i) {
        visits[i] += 1;
    });

    EXPECT_EQ(jobs.worker_count(), 0U);
    EXPECT_EQ(jobs.stats().worker_count, 0U);
    for (const int visit_count : visits) {
        EXPECT_EQ(visit_count, 1);
    }
}

TEST(JobSystem, RuntimeStatsCaptureWorkerAndWaitTime) {
    JobSystem jobs(JobSystemConfig{.worker_count = 2});

    jobs.parallel_for(8, 1, [](std::size_t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    });

    const auto stats = jobs.stats();
    EXPECT_EQ(stats.worker_count, 2U);
    EXPECT_EQ(stats.parallel_for_jobs, 1U);
    EXPECT_EQ(stats.parallel_for_chunks, 8U);
    EXPECT_EQ(stats.parallel_for_items, 8U);
    EXPECT_GT(stats.main_thread_wait_ns, 0U);
    EXPECT_LE(stats.caller_wait_ns, stats.main_thread_wait_ns);
    EXPECT_GT(stats.worker_busy_ns, 0U);
    EXPECT_GT(stats.queue_depth_max, 0U);
    EXPECT_GT(stats.worker_busy_max_ns, 0U);
    EXPECT_LE(stats.worker_busy_min_ns, stats.worker_busy_max_ns);
    EXPECT_LE(stats.worker_idle_min_ns, stats.worker_idle_max_ns);
}

TEST(JobSystem, ParallelReduceMatchesAcrossWorkerCounts) {
    const auto compute = [](std::uint32_t worker_count) {
        JobSystem jobs(JobSystemConfig{.worker_count = worker_count});
        return jobs.parallel_reduce<int>(
            1000,
            13,
            0,
            [](std::size_t i) { return static_cast<int>((i % 17) - 8); },
            [](int lhs, int rhs) { return lhs + rhs; });
    };

    EXPECT_EQ(compute(1), compute(2));
    EXPECT_EQ(compute(1), compute(4));
}

TEST(JobSystem, ExceptionsPropagateToCaller) {
    JobSystem jobs(JobSystemConfig{.worker_count = 2});

    EXPECT_THROW(
        jobs.parallel_for(16, 2, [](std::size_t i) {
            if (i == 5) {
                throw std::runtime_error("boom");
            }
        }),
        std::runtime_error);
}

TEST(JobSystem, RepeatedChunkGroupsFinishBeforeCallerReusesState) {
    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    const auto caller = std::this_thread::get_id();
    std::atomic<std::size_t> worker_visits{0};
    // Short groups repeatedly reuse the same stack for their completion state.
    // TSan must also see the last notification/unlock finish before teardown.
    for (std::size_t pass = 0; pass < 4000; ++pass) {
        std::vector<std::size_t> results(16, 0);
        jobs.parallel_for_chunks(results.size(), [&](std::size_t chunk) {
            if (std::this_thread::get_id() != caller) {
                worker_visits.fetch_add(1, std::memory_order_relaxed);
            }
            std::this_thread::yield();
            results[chunk] = pass + chunk + 1;
        });
        for (std::size_t chunk = 0; chunk < results.size(); ++chunk) {
            ASSERT_EQ(results[chunk], pass + chunk + 1);
        }
    }
    EXPECT_GT(worker_visits.load(), 0U);
}

TEST(JobSystem, RepeatedThrowingGroupsDrainBeforeNextSubmission) {
    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    for (std::size_t pass = 0; pass < 256; ++pass) {
        EXPECT_THROW(jobs.parallel_for_chunks(16, [](std::size_t chunk) {
            std::this_thread::yield();
            if (chunk == 3) {
                throw std::runtime_error("chunk failed");
            }
        }), std::runtime_error);
        std::vector<int> results(16, 0);
        jobs.parallel_for_chunks(results.size(), [&](std::size_t chunk) {
            jobs.parallel_for_chunks(2, [&](std::size_t) { ++results[chunk]; });
        });
        for (const auto result : results) {
            ASSERT_EQ(result, 2);
        }
    }
}

}  // namespace
}  // namespace evolution::sim
