#include "evolution/sim/simulation_app.h"

#include <algorithm>
#include <numeric>
#include <stdexcept>

#include <spdlog/spdlog.h>

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

[[nodiscard]] double total_frame_ms(const FrameTelemetry& telemetry) {
    double total = 0.0;
    for (const auto& sample : telemetry.system_timings) {
        total += sample.duration_ms;
    }
    return total;
}

[[nodiscard]] double percentile(std::vector<double> values, double p) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(
        std::clamp(p, 0.0, 1.0) * static_cast<double>(values.size() - 1));
    return values[index];
}

}  // namespace

SimulationApp::SimulationApp(SimulationConfig config)
    : fixed_dt_(config.fixed_dt),
      jobs_(config.jobs),
      performance_config_(config.performance),
      last_summary_job_stats_(jobs_.stats()) {
    world_.bind_registry(registry_);
    performance_window_.reserve(static_cast<std::size_t>(
        std::max<std::uint64_t>(1, performance_config_.summary_interval_ticks)));
    spdlog::info("Simulation initialized with fixed dt = {}", fixed_dt_);
}

void SimulationApp::tick() {
#ifdef TRACY_ENABLE
    ZoneScoped;
#endif
    begin_tick();
    FrameCommandBuffer frame_commands;
    SimulationContext context{
        registry_,
        fixed_dt_,
        simulation_time_,
        tick_count_,
        FramePhase::Bootstrap,
        &frame_commands,
        &world_,
        &ai_state_,
        &jobs_};
    {
#ifdef TRACY_ENABLE
        ZoneScopedN("FramePipeline");
#endif
        scheduler_.tick_systems(context);
    }
    capture_performance(context.telemetry());
    frame_commands.apply(registry_);
    if (!frame_commands.empty()) {
        throw std::logic_error("Simulation tick ended with pending frame commands");
    }
    end_tick();
#ifdef TRACY_ENABLE
    FrameMark;
#endif
}

void SimulationApp::run_for_steps(std::size_t steps) {
    for (std::size_t i = 0; i < steps; ++i) {
        tick();
    }
}

void SimulationApp::begin_tick() {
    spdlog::trace("Beginning tick {} at sim time {}", tick_count_, simulation_time_);
}

void SimulationApp::end_tick() {
    ++tick_count_;
    simulation_time_ += fixed_dt_;
    spdlog::trace("Finished tick {}. New sim time {}", tick_count_, simulation_time_);
}

void SimulationApp::capture_performance(const FrameTelemetry& telemetry) {
    if (!performance_config_.capture_runtime_metrics) {
        return;
    }

    latest_performance_ = RuntimePerformanceSnapshot{
        .tick = tick_count_,
        .frame_ms = total_frame_ms(telemetry),
        .systems_due = telemetry.systems_due,
        .systems_skipped = telemetry.systems_skipped,
        .jobs = jobs_.stats(),
    };
    performance_window_.push_back(latest_performance_);
    maybe_log_performance_summary();
}

void SimulationApp::maybe_log_performance_summary() {
    const auto interval = std::max<std::uint64_t>(1, performance_config_.summary_interval_ticks);
    if (performance_window_.size() < interval) {
        return;
    }

    std::vector<double> frame_times;
    frame_times.reserve(performance_window_.size());
    for (const auto& sample : performance_window_) {
        frame_times.push_back(sample.frame_ms);
    }

    const auto current_stats = jobs_.stats();
    const auto delta_busy_ns = current_stats.worker_busy_ns - last_summary_job_stats_.worker_busy_ns;
    const auto delta_idle_ns = current_stats.worker_idle_ns - last_summary_job_stats_.worker_idle_ns;
    const auto delta_wait_ns = current_stats.main_thread_wait_ns - last_summary_job_stats_.main_thread_wait_ns;
    const auto delta_jobs = current_stats.parallel_for_jobs - last_summary_job_stats_.parallel_for_jobs;
    const auto delta_chunks = current_stats.parallel_for_chunks - last_summary_job_stats_.parallel_for_chunks;
    const auto delta_items = current_stats.parallel_for_items - last_summary_job_stats_.parallel_for_items;
    const double busy_ms = static_cast<double>(delta_busy_ns) / 1'000'000.0;
    const double idle_ms = static_cast<double>(delta_idle_ns) / 1'000'000.0;
    const double wait_ms = static_cast<double>(delta_wait_ns) / 1'000'000.0;
    const double busy_ratio = (busy_ms + idle_ms) > 0.0 ? busy_ms / (busy_ms + idle_ms) : 0.0;

    spdlog::info(
        "[PERF] ticks={}..{} frame_ms p50={:.3f} p95={:.3f} p99={:.3f} max={:.3f} "
        "workers={} busy={:.1f}% main_wait_ms={:.3f} parallel_for={} chunks={} items={} queue_depth_max={}",
        performance_window_.front().tick,
        performance_window_.back().tick,
        percentile(frame_times, 0.50),
        percentile(frame_times, 0.95),
        percentile(frame_times, 0.99),
        *std::max_element(frame_times.begin(), frame_times.end()),
        current_stats.worker_count,
        busy_ratio * 100.0,
        wait_ms,
        delta_jobs,
        delta_chunks,
        delta_items,
        current_stats.queue_depth_max);

    last_summary_job_stats_ = current_stats;
    performance_window_.clear();
}

}  // namespace evolution::sim
