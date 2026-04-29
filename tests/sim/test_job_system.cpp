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
    EXPECT_GT(stats.worker_busy_ns, 0U);
    EXPECT_GT(stats.queue_depth_max, 0U);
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

}  // namespace
}  // namespace evolution::sim
