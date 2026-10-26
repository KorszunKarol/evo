#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <unordered_map>

#include "evolution/sim_api/command_queue.h"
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
    void set_policy(ProductTimePolicy policy);
    [[nodiscard]] RuntimeStats stats() const;

private:
    void thread_main(SimConfig config);
    void run_one_tick();
    void drain_commands_for_tick(std::uint64_t tick);
    void maybe_publish_snapshot(bool force = false);
    void populate_snapshot_diff(RenderSnapshot& snapshot, bool force);
    [[nodiscard]] std::uint64_t hash_creature_render_state(const CreatureRenderInstance& creature) const noexcept;
    [[nodiscard]] std::uint64_t hash_plant_render_state(const PlantRenderInstance& plant) const noexcept;

    CommandQueue& commands_;
    SnapshotRingBuffer& snapshots_;

    mutable std::mutex policy_mutex_{};
    ProductTimePolicy policy_{};

    std::jthread thread_{};
    std::unique_ptr<EvolutionSim> sim_{};
    // Owned exclusively by the simulation thread while the runner is active.
    std::vector<ProductCommand> pending_commands_{};
    std::unordered_map<StableId, std::uint64_t> last_creature_state_{};
    std::unordered_map<StableId, std::uint64_t> last_plant_state_{};

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<std::uint32_t> requested_steps_{0};
    std::atomic<std::uint64_t> tick_count_{0};
    std::atomic<std::uint64_t> skipped_snapshots_{0};
    std::atomic<std::uint64_t> submitted_commands_{0};
    std::atomic<double> sim_time_s_{0.0};
    std::uint64_t next_snapshot_seq_{1};
};

}  // namespace evolution::sim_api
