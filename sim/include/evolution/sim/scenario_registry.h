#pragma once

#include <span>
#include <string_view>

#include "evolution/sim/scenario.h"

namespace evolution::sim {

enum class ScenarioCategory {
    Product,
    Validation,
    Research,
    Benchmark,
};

enum class ScenarioStability {
    Stable,
    Experimental,
    Deprecated,
};

struct ScenarioDefinition {
    std::string_view name;
    ScenarioCategory category{ScenarioCategory::Product};
    ScenarioStability stability{ScenarioStability::Stable};
    std::string_view description;
    std::string_view validator_label;
    SimulationScenario (*factory)();
};

[[nodiscard]] std::string_view to_string(ScenarioCategory category) noexcept;
[[nodiscard]] std::string_view to_string(ScenarioStability stability) noexcept;

[[nodiscard]] std::span<const ScenarioDefinition> scenario_definitions() noexcept;
[[nodiscard]] const ScenarioDefinition* find_scenario_definition(std::string_view name) noexcept;
[[nodiscard]] SimulationScenario make_registered_scenario(std::string_view name);

}  // namespace evolution::sim
