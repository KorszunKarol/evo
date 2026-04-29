#include "evolution/sim/scenario_registry.h"
#include "evolution/sim/scenario_resolution.h"

#include <cstdlib>
#include <string>
#include <unordered_set>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace evolution::sim {

namespace {

class ScopedEnv {
public:
    ScopedEnv(const char* name, const char* value) : name_(name) {
        if (const char* old = std::getenv(name); old != nullptr) {
            had_old_ = true;
            old_ = old;
        }
        setenv(name, value, 1);
    }

    ~ScopedEnv() {
        if (had_old_) {
            setenv(name_.c_str(), old_.c_str(), 1);
        } else {
            unsetenv(name_.c_str());
        }
    }

private:
    std::string name_;
    bool had_old_{false};
    std::string old_;
};

}  // namespace

TEST(ScenarioRegistry, ListsKnownScenariosAndRejectsUnknown) {
    std::unordered_set<std::string_view> names;
    for (const ScenarioDefinition& definition : scenario_definitions()) {
        names.insert(definition.name);
        EXPECT_NE(definition.factory, nullptr);
    }

    EXPECT_TRUE(names.contains("default"));
    EXPECT_TRUE(names.contains("benchmark"));
    EXPECT_TRUE(names.contains("water_food_tradeoff"));
    EXPECT_TRUE(names.contains("stability_high_density"));
    EXPECT_EQ(find_scenario_definition("not_a_scenario"), nullptr);
    EXPECT_THROW((void)make_registered_scenario("not_a_scenario"), std::invalid_argument);
}

TEST(ScenarioResolution, WaterFoodTradeoffMatchesFactoryKeyFields) {
    ScenarioRequest request{};
    request.scenario_name = "water_food_tradeoff";

    const ResolvedScenario resolved = resolve_scenario(request);
    const SimulationScenario expected = make_water_food_tradeoff_scenario();

    EXPECT_EQ(resolved.provenance.scenario_name, "water_food_tradeoff");
    EXPECT_EQ(resolved.provenance.category, ScenarioCategory::Validation);
    EXPECT_EQ(resolved.scenario.initial_population, expected.initial_population);
    EXPECT_EQ(resolved.scenario.environment.plants.initial_count, expected.environment.plants.initial_count);
    EXPECT_EQ(resolved.scenario.environment.plants.patch_count, expected.environment.plants.patch_count);
    EXPECT_EQ(resolved.scenario.water_ecology.creature_hydration.max_water,
              expected.water_ecology.creature_hydration.max_water);
    EXPECT_EQ(resolved.scenario.telemetry.profile, expected.telemetry.profile);
}

TEST(ScenarioResolution, EnvOverridesApplyInCompatibilityOrder) {
    ScopedEnv preset("SIM_PRESET", "water_food_tradeoff");
    ScopedEnv terrain_size("SIM_TERRAIN_SIZE", "64");
    ScopedEnv terrain_width("SIM_TERRAIN_WIDTH", "96");
    ScopedEnv initial_population("SIM_INITIAL_POPULATION", "42");
    ScopedEnv telemetry_profile("SIM_TELEMETRY_PROFILE", "sampled");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());

    EXPECT_EQ(resolved.scenario.environment.terrain.width_cells, 96);
    EXPECT_EQ(resolved.scenario.environment.terrain.height_cells, 64);
    EXPECT_EQ(resolved.scenario.initial_population, 42U);
    EXPECT_EQ(resolved.scenario.telemetry.profile, TelemetryProfile::Sampled);
    EXPECT_GE(resolved.provenance.applied_overrides.size(), 4U);
}

TEST(ScenarioResolution, InvalidEnvOverridesWarnAndFallBackSafely) {
    ScopedEnv preset("SIM_PRESET", "missing_scenario");
    ScopedEnv terrain_size("SIM_TERRAIN_SIZE", "wide");
    ScopedEnv movement("EVOL_MOVEMENT_MODEL", "hovercraft");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());

    EXPECT_EQ(resolved.provenance.scenario_name, "default");
    EXPECT_EQ(resolved.scenario.environment.terrain.width_cells, make_default_scenario().environment.terrain.width_cells);
    EXPECT_GE(resolved.provenance.warnings.size(), 3U);
}

TEST(ScenarioResolution, ProvenanceJsonContainsScenarioSeedsAndTelemetry) {
    ScenarioRequest request{};
    request.scenario_name = "benchmark";
    request.overrides.initial_population = 12U;
    request.overrides.genome_seed = 99U;

    ResolvedScenario resolved = resolve_scenario(request);
    const auto json = nlohmann::json::parse(resolved.provenance.json);

    EXPECT_EQ(json.at("scenario_name"), "benchmark");
    EXPECT_EQ(json.at("scenario").at("population").at("initial_population"), 12U);
    EXPECT_EQ(json.at("scenario").at("seeds").at("genome_seed"), 99U);
    EXPECT_TRUE(json.at("scenario").at("telemetry").contains("profile"));
    EXPECT_FALSE(resolved.scenario.telemetry.resolved_scenario_json.empty());
}

}  // namespace evolution::sim
