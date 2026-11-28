#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include <unordered_map>

#include "evolution/sim_api/command_queue.h"
#include "evolution/sim_api/product_runtime_policy.h"
#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim_api/runtime_stats.h"
#include "evolution/sim_api/snapshot_ring_buffer.h"

namespace evolution::sim_api {

class SimulationRunner {
public:
    SimulationRunner(CommandQueue& commands, SnapshotRingBuffer& snapshots);
    ~SimulationRunner();

    [[nodiscard]] CommandResult start(const SimConfig& config, ProductTimePolicy policy);
    void stop();

    void set_paused(bool paused) noexcept;
    void request_step() noexcept;
    /// Wall-clock pacing multiplier on target_sim_ticks_per_second, clamped to
    /// [kMinTimeScale, kMaxTimeScale]. The fixed dt never changes, so results stay deterministic.
    void set_time_scale(double scale) noexcept;
    [[nodiscard]] double time_scale() const noexcept;
    static constexpr double kMinTimeScale = 0.25;
    static constexpr double kMaxTimeScale = 8.0;
    [[nodiscard]] RuntimeStats stats() const;

    /// Choose the entity whose inspection the sim thread refreshes with every published snapshot
    /// (0 = none). Read-only: it never changes simulation state.
    void set_inspected_entity(StableId id) noexcept;
    /// The entity the cached inspections below were taken for; 0 before the first refresh.
    [[nodiscard]] StableId latest_inspected_entity() const;
    /// nullopt when nothing was refreshed yet or the entity is gone (or has no AffinityBrain).
    [[nodiscard]] std::optional<EntityInspection> latest_entity_inspection() const;
    [[nodiscard]] std::optional<BrainInspection> latest_brain_inspection() const;

private:
    void thread_main(SimConfig config);
    void run_one_tick();
    void drain_commands_for_tick(std::uint64_t tick);
    void maybe_publish_snapshot(bool force = false);
    void refresh_inspection();
    void populate_snapshot_diff(RenderSnapshot& snapshot, bool force);
    [[nodiscard]] std::uint64_t hash_creature_render_state(const CreatureRenderInstance& creature) const noexcept;

    CommandQueue& commands_;
    SnapshotRingBuffer& snapshots_;

    ProductTimePolicy policy_{};

    std::jthread thread_{};
    std::unique_ptr<EvolutionSim> sim_{};
    // Owned exclusively by the simulation thread while the runner is active.
    std::vector<ProductCommand> pending_commands_{};
    std::unordered_map<StableId, std::uint64_t> last_creature_state_{};

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<double> time_scale_{1.0};
    std::atomic<std::uint32_t> requested_steps_{0};
    std::atomic<std::uint64_t> tick_count_{0};
    std::atomic<std::uint64_t> skipped_snapshots_{0};
    std::atomic<std::uint64_t> submitted_commands_{0};
    std::atomic<double> sim_time_s_{0.0};
    std::uint64_t next_snapshot_seq_{1};

    std::atomic<StableId> inspected_entity_id_{0};
    std::atomic<bool> inspection_dirty_{false};
    mutable std::mutex inspection_mutex_;
    StableId cached_inspected_id_{0};
    std::uint64_t inspected_tick_{~std::uint64_t{0}};  ///< Sim thread only.
    std::optional<EntityInspection> cached_entity_inspection_{};
    std::optional<BrainInspection> cached_brain_inspection_{};
};

}  // namespace evolution::sim_api
