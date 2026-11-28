#pragma once

#include "evolution/sim_api/command_queue.h"
#include "evolution/sim_api/runtime_stats.h"
#include "evolution/sim_api/simulation_runner.h"
#include "evolution/sim_api/snapshot_ring_buffer.h"

namespace evolution::sim_api {

class ProductRuntime {
public:
    ProductRuntime();
    ~ProductRuntime();

    [[nodiscard]] CommandResult start(const SimConfig& config, ProductTimePolicy policy);
    void stop();

    void set_paused(bool paused);
    void step_one_tick();
    /// Fixed ticks per wall-clock second relative to the policy rate, clamped to [0.25, 8].
    void set_time_scale(double scale) noexcept;
    [[nodiscard]] double time_scale() const noexcept;

    [[nodiscard]] std::uint64_t submit_command(ProductCommand command);
    [[nodiscard]] bool acquire_render_frame(RenderFrameView& out, double presentation_time_s = -1.0) const;
    [[nodiscard]] RuntimeStats stats() const;

    /// Live inspection, refreshed by the sim thread with every published snapshot.
    void set_inspected_entity(StableId id) noexcept;
    [[nodiscard]] StableId latest_inspected_entity() const;
    [[nodiscard]] std::optional<EntityInspection> latest_entity_inspection() const;
    [[nodiscard]] std::optional<BrainInspection> latest_brain_inspection() const;

private:
    CommandQueue commands_{};
    SnapshotRingBuffer snapshots_{};
    SimulationRunner runner_;
};

}  // namespace evolution::sim_api
