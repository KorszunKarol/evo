#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "evolution/sim/components/core.h"
#include "evolution/sim_api/sim_command.h"
#include "evolution/sim_api/sim_config.h"
#include "evolution/sim_api/sim_inspection.h"
#include "evolution/sim_api/sim_result.h"
#include "evolution/sim_api/sim_snapshot.h"

namespace evolution::sim_api {

class EvolutionSim {
public:
    explicit EvolutionSim(SimConfig config = {});
    ~EvolutionSim();

    EvolutionSim(const EvolutionSim&) = delete;
    EvolutionSim& operator=(const EvolutionSim&) = delete;
    EvolutionSim(EvolutionSim&&) noexcept;
    EvolutionSim& operator=(EvolutionSim&&) noexcept;

    void reset(const SimConfig& config);
    void tick();
    void tick_n(std::uint32_t count);

    [[nodiscard]] double time() const noexcept;
    [[nodiscard]] std::uint64_t tick_count() const noexcept;

    [[nodiscard]] WorldSnapshot build_world_snapshot(const SnapshotConfig& config = {}) const;
    [[nodiscard]] std::optional<EntityInspection> inspect_entity(sim::EntityStableId id) const;
    /// Graph and live state of an AffinityBrain creature; nullopt for other brain kinds.
    [[nodiscard]] std::optional<BrainInspection> inspect_brain(sim::EntityStableId id) const;
    [[nodiscard]] std::optional<sim::EntityStableId> pick_nearest(const PickRay& ray) const;
    [[nodiscard]] std::vector<sim::EntityStableId> query_entities(const QueryShape& shape,
                                                                  const QueryFilter& filter) const;

    [[nodiscard]] CommandResult submit_command(const SimCommand& command);
    [[nodiscard]] TelemetryHudSnapshot latest_telemetry_summary() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace evolution::sim_api
