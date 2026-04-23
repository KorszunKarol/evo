#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/simulation_world.h"

namespace evolution::sim {

enum class FramePhase : std::size_t {
    Bootstrap = 0,
    WorldUpdate = 1,
    ResolveWorld = 2,
    CommitWorld = 3,
    RefreshDerivedState = 4,
    Decide = 5,
    ResolveEcology = 6,
    CommitEcology = 7,
    Physics = 8,
    RefreshPopulationState = 9,
    ResolvePopulationControl = 10,
    CommitPopulationControl = 11,
    Accounting = 12,
    Count = 13
};

struct SystemTimingSample {
    FramePhase phase{FramePhase::Bootstrap};
    std::string system_name{};
    double duration_ms{0.0};
};

struct FrameTelemetry {
    std::vector<SystemTimingSample> system_timings{};

    void clear() { system_timings.clear(); }

    void record_system_timing(FramePhase phase, std::string_view system_name, double duration_ms) {
        system_timings.push_back(SystemTimingSample{
            .phase = phase,
            .system_name = std::string(system_name),
            .duration_ms = duration_ms,
        });
    }
};

///
/// @brief Bundles state passed to systems during a simulation tick.
///
/// @details Provides world access, timing metadata, and frame-scoped deferred commands.
/// @threadsafe Not thread-safe; callers must ensure exclusive access when used across threads.
///
class SimulationContext {
public:
    ///
    /// @brief Constructs a context object bound to an ECS registry.
    ///
    /// @param registry entt::registry& Underlying registry storing entity data.
    /// @param fixed_dt double Fixed timestep duration in seconds.
    /// @param sim_time double Elapsed simulation time in seconds.
    ///
    SimulationContext(entt::registry& registry, double fixed_dt, double sim_time)
        : registry_(registry),
          fixed_dt_(fixed_dt),
          sim_time_(sim_time),
          inline_world_(registry),
          inline_commands_(&registry),
          command_buffer_(&inline_commands_),
          world_(&inline_world_) {}

    SimulationContext(entt::registry& registry,
                      double fixed_dt,
                      double sim_time,
                      std::size_t tick_count,
                      FramePhase phase,
                      FrameCommandBuffer* command_buffer,
                      SimulationWorld* world = nullptr)
        : registry_(registry),
          fixed_dt_(fixed_dt),
          sim_time_(sim_time),
          tick_count_(tick_count),
          phase_(phase),
          inline_world_(registry),
          inline_commands_(&registry),
          command_buffer_(command_buffer != nullptr ? command_buffer : &inline_commands_),
          world_(world != nullptr ? world : &inline_world_) {}

    ///
    /// @brief Retrieves the mutable registry reference.
    ///
    /// @return entt::registry& Reference allowing system modifications.
    ///
    [[nodiscard]] entt::registry& registry() { return registry_; }

    ///
    /// @brief Retrieves the immutable registry reference.
    ///
    /// @return const entt::registry& Reference for read-only operations.
    ///
    [[nodiscard]] const entt::registry& registry() const { return registry_; }

    ///
    /// @brief Reports the fixed timestep value.
    ///
    /// @return double Duration per tick in seconds.
    ///
    [[nodiscard]] double fixed_dt() const { return fixed_dt_; }

    ///
    /// @brief Reports the current simulation time.
    ///
    /// @return double Elapsed simulation time in seconds.
    ///
    [[nodiscard]] double simulation_time() const { return sim_time_; }

    [[nodiscard]] std::size_t tick_count() const noexcept { return tick_count_; }

    [[nodiscard]] FramePhase phase() const noexcept { return phase_; }

    [[nodiscard]] FrameCommandBuffer& commands() noexcept { return *command_buffer_; }
    [[nodiscard]] const FrameCommandBuffer& commands() const noexcept { return *command_buffer_; }
    [[nodiscard]] SimulationWorld& world() noexcept { return *world_; }
    [[nodiscard]] const SimulationWorld& world() const noexcept { return *world_; }

    [[nodiscard]] PerceptionCache& perception() noexcept { return perception_; }
    [[nodiscard]] const PerceptionCache& perception() const noexcept { return perception_; }
    [[nodiscard]] DecisionBuffer& decisions() noexcept { return decisions_; }
    [[nodiscard]] const DecisionBuffer& decisions() const noexcept { return decisions_; }
    [[nodiscard]] FrameTelemetry& telemetry() noexcept { return frame_telemetry_; }
    [[nodiscard]] const FrameTelemetry& telemetry() const noexcept { return frame_telemetry_; }

    void set_phase(FramePhase phase) noexcept { phase_ = phase; }

    /// @brief Resize internal caches to match current registry capacity.
    /// Call once per tick before systems access perception/decisions.
    void prepare_caches() {
        const auto entity_capacity = registry_.storage<entt::entity>().size();
        perception_.prepare(entity_capacity);
        decisions_.prepare(entity_capacity);
    }

private:
    /// @brief Reference to the central ECS registry.
    entt::registry& registry_;
    /// @brief Fixed timestep interval.
    double fixed_dt_{0.0};
    /// @brief Elapsed simulation time at context creation.
    double sim_time_{0.0};
    /// @brief Tick index associated with this frame.
    std::size_t tick_count_{0};
    /// @brief Active frame phase while the scheduler executes.
    FramePhase phase_{FramePhase::Bootstrap};
    /// @brief Inline world facade used by direct tests that construct bare contexts.
    SimulationWorld inline_world_;
    /// @brief Inline commands used by direct system tests for immediate execution.
    FrameCommandBuffer inline_commands_;
    /// @brief Frame-level command queue used by the application runtime.
    FrameCommandBuffer* command_buffer_{nullptr};
    /// @brief Typed access to runtime services and derived state.
    SimulationWorld* world_{nullptr};
    PerceptionCache perception_{};
    DecisionBuffer decisions_{};
    FrameTelemetry frame_telemetry_{};
};

}  // namespace evolution::sim
