#include "evolution/sim/scheduler.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <spdlog/spdlog.h>

#include "evolution/sim/job_system.h"
#include "evolution/sim/simulation_context.h"

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

namespace evolution::sim {

std::vector<NamedStateDigest> Scheduler::state_digests() const {
  std::vector<NamedStateDigest> result;
  StateDigestBuilder schedule;
  const auto& [stages] = *this;
  for (std::size_t stage_index = 0; stage_index < stages.size(); ++stage_index) {
    schedule.add(stage_index);
    for (const auto& entry : stages[stage_index]) {
      const auto& [system, policy, has_run, last_run_tick] = entry;
      StateDigestBuilder state;
      const auto coverage = system->append_state_digest(state);
      if (coverage == StateDigestCoverage::Observer) continue;
      const auto& [mode, interval, offset, accumulate, max_dt] = policy;
      schedule.fields(system->name(), mode, interval, offset, accumulate, max_dt,
                      has_run, last_run_tick);
      state.add(coverage);
      result.push_back({"system_" + std::to_string(stage_index) + "_" +
                        std::to_string(result.size()) + "_" + std::string(system->name()) +
                        (coverage == StateDigestCoverage::Covered ? "_covered" : "_uncovered"), state.finish()});
    }
  }
  result.push_back({"schedule", schedule.finish()});
  return result;
}


namespace {

[[nodiscard]] bool is_commit_stage(Scheduler::SystemStage stage) noexcept {
  return stage == Scheduler::SystemStage::CommitWorld ||
         stage == Scheduler::SystemStage::CommitEcology ||
         stage == Scheduler::SystemStage::CommitPopulationControl;
}

[[nodiscard]] JobSystemStats
job_stats_delta(const JobSystemStats &before,
                const JobSystemStats &after) noexcept {
  return JobSystemStats{
      .worker_count = after.worker_count,
      .parallel_for_jobs = after.parallel_for_jobs - before.parallel_for_jobs,
      .parallel_for_chunks =
          after.parallel_for_chunks - before.parallel_for_chunks,
      .parallel_for_items =
          after.parallel_for_items - before.parallel_for_items,
      .main_thread_wait_ns =
          after.main_thread_wait_ns - before.main_thread_wait_ns,
      .caller_busy_ns = after.caller_busy_ns - before.caller_busy_ns,
      .worker_busy_ns = after.worker_busy_ns - before.worker_busy_ns,
      .worker_idle_ns = after.worker_idle_ns - before.worker_idle_ns,
      .queue_depth_max = after.queue_depth_max,
      .worker_busy_min_ns = after.worker_busy_min_ns,
      .worker_busy_max_ns = after.worker_busy_max_ns,
      .worker_idle_min_ns = after.worker_idle_min_ns,
      .worker_idle_max_ns = after.worker_idle_max_ns,
  };
}

} // namespace

void Scheduler::add_system(std::unique_ptr<ISystem> system) {
  add_system(SystemStage::ResolveEcology, std::move(system));
}

void Scheduler::add_system(SystemStage stage, std::unique_ptr<ISystem> system) {
  add_system(stage, std::move(system), SystemTimingPolicy{});
}

void Scheduler::add_system(SystemStage stage, std::unique_ptr<ISystem> system,
                           SystemTimingPolicy policy) {
  if (!system) {
    return;
  }
  if (policy.interval_ticks == 0) {
    policy.interval_ticks = 1;
  }
  const auto idx = static_cast<std::size_t>(stage);
  staged_systems_[idx].push_back(ScheduledSystem{
      .system = std::move(system),
      .policy = policy,
      .has_run = false,
      .last_run_tick = 0,
  });
}

void Scheduler::tick_systems(SimulationContext &context) {
  // Monotonic: high_resolution_clock aliases the wall clock here, which can step
  // backwards and produced negative system timings.
  using Clock = std::chrono::steady_clock;
  using Ms = std::chrono::duration<double, std::milli>;

  context.prepare_caches();
  context.begin_ai_tick();

  for (std::size_t idx = 0; idx < staged_systems_.size(); ++idx) {
    const auto phase = static_cast<SystemStage>(idx);
    context.set_phase(phase);

    if (is_commit_stage(phase)) {
      context.commands().apply(context.registry());
    }

    for (auto &entry : staged_systems_[idx]) {
      auto &system = entry.system;
      const auto &policy = entry.policy;
      const std::uint32_t interval_ticks =
          std::max<std::uint32_t>(1, policy.interval_ticks);
      const bool due =
          policy.mode == CadenceMode::EveryTick || interval_ticks <= 1 ||
          ((context.tick_count() + policy.phase_offset) % interval_ticks) == 0;

      if (!due) {
        context.telemetry().record_system_skip(phase, system->name());
        continue;
      }

      const std::uint32_t elapsed_ticks =
          entry.has_run ? static_cast<std::uint32_t>(std::max<std::size_t>(
                              1, context.tick_count() - entry.last_run_tick))
                        : 1U;
      const double raw_effective_dt =
          policy.accumulate_dt
              ? static_cast<double>(elapsed_ticks) * context.fixed_dt()
              : context.fixed_dt();
      const double effective_dt =
          std::min(raw_effective_dt, policy.max_effective_dt_s);
      context.set_elapsed_ticks_for_system(elapsed_ticks);
      context.set_effective_dt(effective_dt);

#ifdef TRACY_ENABLE
      ZoneScoped;
      ZoneText(system->name().data(), system->name().size());
#endif
      const JobSystemStats jobs_before = context.jobs() != nullptr
                                             ? context.jobs()->stats()
                                             : JobSystemStats{};
      const auto t0 = Clock::now();
      system->tick(context);
      const auto t1 = Clock::now();
      const JobSystemStats jobs_after = context.jobs() != nullptr
                                            ? context.jobs()->stats()
                                            : JobSystemStats{};
      entry.has_run = true;
      entry.last_run_tick = context.tick_count();
      const double ms = Ms(t1 - t0).count();
      const JobSystemStats jobs_delta =
          job_stats_delta(jobs_before, jobs_after);
      context.telemetry().record_system_timing(
          phase, system->name(), ms,
          context.jobs() != nullptr ? &jobs_delta : nullptr);
      // Wall-time share per system over each 30 s of sim time, for profiling (log only).
      {
        static std::map<std::string, double, std::less<>> totals;
        static std::uint64_t window_start = 0;
        auto it = totals.find(system->name());
        if (it == totals.end()) it = totals.emplace(std::string(system->name()), 0.0).first;
        it->second += ms;
        if (context.tick_count() >= window_start + 1800) {
          std::vector<std::pair<double, std::string>> top;
          double sum = 0.0;
          for (const auto& [name, t] : totals) { top.emplace_back(t, name); sum += t; }
          std::sort(top.rbegin(), top.rend());
          std::string line;
          for (std::size_t i = 0; i < std::min<std::size_t>(8, top.size()); ++i)
            line += fmt::format(" {}={:.0f}", top[i].second, top[i].first);
          spdlog::info("[timing t={:.0f}s] total_ms={:.0f} ms_per_tick={:.2f}{}", context.simulation_time(), sum,
                       sum / 1800.0, line);
          totals.clear();
          window_start = context.tick_count();
        }
      }
      // Log abnormally slow systems for profiling; threshold avoids spam.
      const double slow_threshold_ms = (system->name() == "flora_v2" || system->name() == "flora_v3") ? 1000.0 * context.fixed_dt() * 2 : 5.0;
      if (ms > slow_threshold_ms) {
        spdlog::warn("[SLOW SYSTEM] {} took {:.2f} ms", system->name(), ms);
      }
    }
  }

  context.set_effective_dt(context.fixed_dt());
  context.set_elapsed_ticks_for_system(1);
  context.commands().apply(context.registry());
}

} // namespace evolution::sim
