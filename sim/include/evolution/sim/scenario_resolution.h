#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_registry.h"

namespace evolution::sim {

struct ScenarioOverrideRecord {
    std::string name;
    std::string value;
    std::string source;
};

struct ScenarioWarning {
    std::string name;
    std::string value;
    std::string message;
};

struct ScenarioOverrides {
    std::optional<double> fixed_dt;
    std::optional<std::uint32_t> worker_count;
    std::optional<bool> serial_jobs;
    std::optional<bool> deterministic_parallel;
    std::optional<double> basal_rate_scale;
    std::optional<double> plant_growth_scale;
    std::optional<double> max_age_seconds;
    std::optional<double> starting_energy_fraction;
    std::optional<std::size_t> terrain_size;
    std::optional<std::size_t> terrain_width;
    std::optional<std::size_t> terrain_height;
    std::optional<std::size_t> initial_population;
    std::optional<std::size_t> initial_plants;
    std::optional<std::uint64_t> genome_seed;
    std::optional<std::uint64_t> reproduction_seed;
};

struct ScenarioRequest {
    std::string scenario_name{"default"};
    ScenarioOverrides overrides{};
    std::vector<ScenarioOverrideRecord> raw_overrides{};
    std::vector<ScenarioWarning> warnings{};

    [[nodiscard]] static ScenarioRequest from_environment();
};

struct ScenarioProvenance {
    std::string scenario_name{"default"};
    std::string requested_scenario_name{"default"};
    ScenarioCategory category{ScenarioCategory::Product};
    ScenarioStability stability{ScenarioStability::Stable};
    std::string description;
    std::string validator_label;
    std::vector<ScenarioOverrideRecord> applied_overrides{};
    std::vector<ScenarioWarning> warnings{};
    std::string resolved_run_id{"default"};
    std::string json;
};

struct ResolvedScenario {
    SimulationScenario scenario{};
    ScenarioProvenance provenance{};
};

[[nodiscard]] ResolvedScenario resolve_scenario(const ScenarioRequest& request);
[[nodiscard]] std::string scenario_provenance_json(const SimulationScenario& scenario,
                                                   const ScenarioProvenance& provenance);

void apply_scenario_overrides(SimulationScenario& scenario,
                              const ScenarioOverrides& overrides,
                              std::vector<ScenarioOverrideRecord>& applied,
                              std::string_view source);

}  // namespace evolution::sim
