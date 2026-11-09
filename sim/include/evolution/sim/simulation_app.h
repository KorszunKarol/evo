#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/runtime_contracts.h"
#include "evolution/sim/scheduler.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

struct RuntimePerformanceConfig {
    bool capture_runtime_metrics{true};
    std::uint64_t summary_interval_ticks{300};
};

struct RuntimePerformanceSnapshot {
    std::size_t tick{0};
    double frame_ms{0.0};
    std::uint64_t systems_due{0};
    std::uint64_t systems_skipped{0};
    JobSystemStats jobs{};
};

///
/// @brief Configuration options for initializing a simulation instance.
///
struct SimulationConfig {
    /// @brief Fixed timestep duration in seconds (default: 1/60).
    double fixed_dt{1.0 / 60.0};
    JobSystemConfig jobs{};
    RuntimePerformanceConfig performance{};
};

///
/// @brief High-level façade managing simulation lifecycle and systems.
///
/// @details Owns the ECS registry and orchestrates tick progression for testing and headless execution.
/// @threadsafe Not thread-safe; caller must guarantee serialized tick invocation.
///
class SimulationApp : public IWorldTime {
public:
    ///
    /// @brief Constructs a simulation with the provided configuration.
    ///
    /// @param config SimulationConfig Optional configuration with timestep overrides.
    ///
    explicit SimulationApp(SimulationConfig config = {});

    ///
    /// @brief Advances the simulation by one fixed timestep.
    ///
    /// @note Invokes all registered systems sequentially.
    /// @complexity O(S) where S is the number of registered systems.
    /// @notthreadsafe Intended for main simulation thread execution.
    ///
    void tick();

    ///
    /// @brief Runs the simulation for a specified number of steps.
    ///
    /// @param steps std::size_t Positive number of ticks to execute.
    /// @complexity O(S * steps) where S is the number of registered systems.
    /// @notthreadsafe Uses sequential tick invocations on the main thread.
    ///
    void run_for_steps(std::size_t steps);

    ///
    /// @brief Exposes the mutable ECS registry.
    ///
    /// @return entt::registry& Reference to internal registry state.
    /// @notthreadsafe Mutations require single-threaded access.
    ///
    [[nodiscard]] entt::registry& registry() { return registry_; }
    [[nodiscard]] const entt::registry& registry() const { return registry_; }

    ///
    /// @brief Provides access to the scheduler for system management.
    ///
    /// @return Scheduler& Reference to the scheduler instance.
    /// @notthreadsafe Scheduler manipulations must happen on the main thread.
    ///
    [[nodiscard]] Scheduler& scheduler() { return scheduler_; }
    [[nodiscard]] Scheduler& pipeline() { return scheduler_; }
    [[nodiscard]] SimulationWorld& world() noexcept { return world_; }
    [[nodiscard]] const SimulationWorld& world() const noexcept { return world_; }
    [[nodiscard]] JobSystem& jobs() noexcept { return jobs_; }
    [[nodiscard]] const JobSystem& jobs() const noexcept { return jobs_; }
    [[nodiscard]] const RuntimePerformanceSnapshot& latest_performance() const noexcept {
        return latest_performance_;
    }
    [[nodiscard]] RuntimeAiState& ai_state() noexcept { return ai_state_; }
    [[nodiscard]] const RuntimeAiState& ai_state() const noexcept { return ai_state_; }

    ///
    /// @brief Fetches the accumulated simulation time.
    ///
    /// @return double Elapsed time in seconds.
    /// @notthreadsafe Value may change concurrently if ticks run on another thread.
    ///
    [[nodiscard]] double simulation_time() const noexcept override { return simulation_time_; }

    ///
    /// @brief Retrieves the configured fixed timestep duration.
    ///
    /// @return double Time per tick in seconds.
    /// @threadsafe Read-only constant value.
    ///
    [[nodiscard]] double fixed_dt() const noexcept override { return fixed_dt_; }

    [[nodiscard]] std::size_t tick_count() const noexcept override { return tick_count_; }

private:
    /// @brief Hook executed at the beginning of each tick for logging/metrics.
    void begin_tick();
    /// @brief Hook executed after systems complete; updates internal time counters.
    void end_tick();
    void capture_performance(const FrameTelemetry& telemetry);
    void maybe_log_performance_summary();

    /// @brief Entity registry storing component data.
    entt::registry registry_{};
    /// @brief Scheduler managing system execution order.
    Scheduler scheduler_{};
    /// @brief Fixed timestep value in seconds.
    double fixed_dt_{0.0};
    /// @brief Accumulated simulation time in seconds.
    double simulation_time_{0.0};
    /// @brief Total number of ticks executed so far.
    std::size_t tick_count_{0};
    /// @brief Typed runtime service facade shared across frame contexts.
    SimulationWorld world_{};
    RuntimeAiState ai_state_{};
    JobSystem jobs_{};
    RuntimePerformanceConfig performance_config_{};
    RuntimePerformanceSnapshot latest_performance_{};
    JobSystemStats last_summary_job_stats_{};
    std::vector<RuntimePerformanceSnapshot> performance_window_{};
};

}  // namespace evolution::sim
