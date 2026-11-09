#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "evolution/sim/frame_phase.h"
#include "evolution/sim/state_digest.h"

namespace evolution::sim {

// Systems only see the context by reference; its full definition (world, EnTT, jobs) stays
// out of every system header.
class SimulationContext;

///
/// @brief Interface for systems executed each simulation tick.
///
/// @details Systems encapsulate independent logic (physics, AI, metabolism) and operate over the shared ECS state.
/// @threadsafe Implementations must provide their own synchronization if accessing shared resources across threads.
///
enum class StateDigestCoverage { Uncovered, Covered, Observer };

class ISystem {
public:
    /// @brief Virtual destructor for safe polymorphic deletion.
    virtual ~ISystem() = default;

    // Post-tick diagnostic only; uncovered owners remain explicit in checkpoints.
    virtual StateDigestCoverage append_state_digest(StateDigestBuilder&) const {
        return StateDigestCoverage::Uncovered;
    }

    ///
    /// @brief Performs a single tick of system logic.
    ///
    /// @param context SimulationContext& Provides access to world state and timing information.
    /// @complexity Implementation-defined; commonly O(entity_count).
    /// @notthreadsafe Systems typically mutate shared state and must provide their own synchronization if used concurrently.
    ///
    virtual void tick(SimulationContext& context) = 0;

    ///
    /// @brief Returns a human-readable system name used for logging and debugging.
    ///
    /// @return std::string_view Persistent name string.
    /// @threadsafe Implementations should provide thread-safe access if queried concurrently.
    ///
    virtual std::string_view name() const = 0;
};

enum class CadenceMode {
    EveryTick,
    FixedIntervalTicks,
    StaggeredEntityBuckets,
};

struct SystemTimingPolicy {
    CadenceMode mode{CadenceMode::EveryTick};
    std::uint32_t interval_ticks{1};
    std::uint32_t phase_offset{0};
    bool accumulate_dt{true};
    double max_effective_dt_s{0.25};
};

///
/// @brief Manages ordered execution of registered systems.
///
/// @note Systems run sequentially; parallel execution will be introduced in later milestones.
///
class Scheduler {
public:
    using SystemStage = FramePhase;

    [[nodiscard]] std::vector<NamedStateDigest> state_digests() const;

    ///
    /// @brief Adds a system to the execution list in registration order.
    ///
    /// @param system std::unique_ptr<ISystem> Ownership-transferring pointer to system instance.
    /// @warning Passing nullptr results in undefined behavior; callers must provide a valid system.
    /// @complexity O(1)
    /// @notthreadsafe Should be invoked during simulation setup on the main thread.
    ///
    void add_system(std::unique_ptr<ISystem> system);

    ///
    /// @brief Adds a system to a specific execution stage.
    ///
    /// @param stage Stage bucket used to enforce high-level ordering.
    /// @param system Ownership-transferring pointer to system instance.
    ///
    void add_system(SystemStage stage, std::unique_ptr<ISystem> system);

    void add_system(SystemStage stage,
                    std::unique_ptr<ISystem> system,
                    SystemTimingPolicy policy);

    ///
    /// @brief Invokes all registered systems using the supplied context.
    ///
    /// @param context SimulationContext& Shared tick context propagated to each system.
    /// @complexity O(N) where N is the number of registered systems.
    /// @notthreadsafe Executes sequentially on the simulation thread.
    ///
    void tick_systems(SimulationContext& context);

private:
    struct ScheduledSystem {
        std::unique_ptr<ISystem> system{};
        SystemTimingPolicy policy{};
        bool has_run{false};
        std::size_t last_run_tick{0};
    };

    /// @brief Systems grouped by stage; each stage preserves insertion order.
    std::array<std::vector<ScheduledSystem>, static_cast<std::size_t>(FramePhase::Count)>
        staged_systems_{};
};

}  // namespace evolution::sim
