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
    void set_time_policy(ProductTimePolicy policy);

    [[nodiscard]] std::uint64_t submit_command(ProductCommand command);
    [[nodiscard]] bool acquire_render_frame(RenderFrameView& out, double presentation_time_s = -1.0) const;
    [[nodiscard]] RuntimeStats stats() const;

private:
    CommandQueue commands_{};
    SnapshotRingBuffer snapshots_{};
    SimulationRunner runner_;
};

}  // namespace evolution::sim_api
