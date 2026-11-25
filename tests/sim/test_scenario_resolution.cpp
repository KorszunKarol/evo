#include "evolution/sim/scenario_registry.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/environment/plant_systems.h"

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
    EXPECT_TRUE(names.contains("patch_no_depletion"));
    EXPECT_TRUE(names.contains("patch_no_recovery_lag"));
    EXPECT_TRUE(names.contains("patch_no_succession_stage"));
    EXPECT_TRUE(names.contains("patch_no_corpse_nutrients"));
    EXPECT_TRUE(names.contains("patch_no_patch_sensors"));
    EXPECT_TRUE(names.contains("patch_no_personal_patch_memory"));
    EXPECT_TRUE(names.contains("patch_no_plant_defense_costs"));
    EXPECT_TRUE(names.contains("patch_no_reproduction_density_gate"));
    EXPECT_TRUE(names.contains("patch_autonomous_strategy_validation"));
    EXPECT_TRUE(names.contains("patch_autonomous_strategy_no_scaffold"));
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

TEST(ScenarioResolution, BrainCurlAndDistanceModeOverrides) {
    {
        const ResolvedScenario defaults = resolve_scenario(ScenarioRequest::from_environment());
        EXPECT_TRUE(defaults.scenario.reproduction.affinity_curl);
        EXPECT_EQ(defaults.scenario.reproduction.affinity_distance_mode, genetics::AffinityDistanceMode::Expressed);
    }
    ScopedEnv curl("EVOL_BRAIN_CURL", "0");
    ScopedEnv mode("EVOL_BRAIN_DISTANCE_MODE", "behavioral");
    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());
    EXPECT_FALSE(resolved.scenario.reproduction.affinity_curl);
    EXPECT_EQ(resolved.scenario.reproduction.affinity_distance_mode, genetics::AffinityDistanceMode::Behavioral);
    EXPECT_TRUE(resolved.provenance.warnings.empty());
}

TEST(ScenarioResolution, InvalidEnvOverridesWarnAndFallBackSafely) {
    ScopedEnv preset("SIM_PRESET", "missing_scenario");
    ScopedEnv terrain_size("SIM_TERRAIN_SIZE", "wide");
    ScopedEnv feeding("EVOL_FEEDING_RATE_SCALE", "hovercraft");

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
    EXPECT_FALSE(json.at("scenario").at("evolution").at("freeze_evolution").get<bool>());
    EXPECT_TRUE(json.at("scenario").at("telemetry").contains("profile"));
    EXPECT_FALSE(resolved.scenario.telemetry.resolved_scenario_json.empty());
}

TEST(ScenarioResolution, PatchAblationEnvOverridesReachProvenance) {
    ScopedEnv preset("SIM_PRESET", "patch_mosaic_validation");
    ScopedEnv ablation("EVOL_PATCH_ABLATION", "no_depletion,no_patch_sensors,no_patch_food_gradient_sensors,no_food_payoff_sensors,no_plant_defense_costs");
    ScopedEnv density("EVOL_REPRODUCTION_DENSITY_GATE", "0");
    ScopedEnv min_feeds("EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS", "7");
    ScopedEnv min_recent_feeds("EVOL_REPRODUCTION_MIN_RECENT_SUCCESSFUL_FEEDS", "3");
    ScopedEnv feed_window("EVOL_REPRODUCTION_SUCCESSFUL_FEED_WINDOW_TICKS", "400");
    ScopedEnv asexual_start("EVOL_ASEXUAL_OFFSPRING_START_ENERGY_FRAC", "0.33");
    ScopedEnv sexual_start("EVOL_SEXUAL_OFFSPRING_START_ENERGY_FRAC", "0.44");
    ScopedEnv freeze("EVOL_FREEZE_EVOLUTION", "1");
    ScopedEnv pursuit_blend("EVOL_PREDATION_LOCOMOTION_PURSUIT_BLEND", "0.42");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());
    const auto json = nlohmann::json::parse(resolved.provenance.json);
    const auto& patch = json.at("scenario").at("patch_ecology");
    const auto& brain = json.at("scenario").at("brain_and_movement");
    const auto& reproduction = json.at("scenario").at("reproduction");

    EXPECT_FALSE(resolved.scenario.patch_ecology.enable_depletion);
    EXPECT_FALSE(resolved.scenario.enable_patch_sensors);
    EXPECT_FALSE(resolved.scenario.enable_patch_food_gradient_sensors);
    EXPECT_FALSE(resolved.scenario.enable_food_payoff_sensors);
    EXPECT_FALSE(resolved.scenario.enable_plant_defense_costs);
    EXPECT_FALSE(resolved.scenario.enable_reproduction_density_gate);
    EXPECT_EQ(resolved.scenario.min_successful_feeds_for_reproduction, 7U);
    EXPECT_EQ(resolved.scenario.min_recent_successful_feeds_for_reproduction, 3U);
    EXPECT_EQ(resolved.scenario.successful_feed_window_ticks, 400U);
    EXPECT_DOUBLE_EQ(resolved.scenario.asexual_offspring_start_energy_fraction, 0.33);
    EXPECT_DOUBLE_EQ(resolved.scenario.sexual_offspring_start_energy_fraction, 0.44);
    EXPECT_TRUE(resolved.scenario.freeze_evolution);
    EXPECT_DOUBLE_EQ(resolved.scenario.predation_locomotion_pursuit_blend, 0.42);
    EXPECT_FALSE(patch.at("enable_depletion").get<bool>());
    EXPECT_FALSE(patch.at("enable_plant_defense_costs").get<bool>());
    EXPECT_FALSE(patch.at("enable_reproduction_density_gate").get<bool>());
    EXPECT_FALSE(brain.at("enable_patch_sensors").get<bool>());
    EXPECT_FALSE(brain.at("enable_patch_food_gradient_sensors").get<bool>());
    EXPECT_FALSE(brain.at("enable_food_payoff_sensors").get<bool>());
    EXPECT_EQ(reproduction.at("min_successful_feeds_for_reproduction").get<std::uint32_t>(), 7U);
    EXPECT_EQ(reproduction.at("min_recent_successful_feeds_for_reproduction").get<std::uint32_t>(), 3U);
    EXPECT_EQ(reproduction.at("successful_feed_window_ticks").get<std::uint32_t>(), 400U);
    EXPECT_DOUBLE_EQ(json.at("scenario").at("tuning").at("asexual_offspring_start_energy_fraction").get<double>(),
                     0.33);
    EXPECT_DOUBLE_EQ(json.at("scenario").at("tuning").at("sexual_offspring_start_energy_fraction").get<double>(),
                     0.44);
    EXPECT_TRUE(json.at("scenario").at("evolution").at("freeze_evolution").get<bool>());
    EXPECT_DOUBLE_EQ(json.at("scenario").at("tuning").at("predation_locomotion_pursuit_blend").get<double>(),
                     0.42);
}

TEST(ScenarioResolution, PatchFoodGradientSensorEnvOverrideReachesProvenance) {
    ScopedEnv preset("SIM_PRESET", "patch_autonomous_strategy_validation");
    ScopedEnv gradient_sensors("EVOL_PATCH_FOOD_GRADIENT_SENSORS", "0");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());
    const auto json = nlohmann::json::parse(resolved.provenance.json);
    const auto& brain = json.at("scenario").at("brain_and_movement");

    bool found_override = false;
    for (const ScenarioOverrideRecord& override_record : resolved.provenance.applied_overrides) {
        if (override_record.name == "EVOL_PATCH_FOOD_GRADIENT_SENSORS") {
            found_override = true;
            EXPECT_EQ(override_record.value, "0");
            EXPECT_EQ(override_record.source, "environment");
        }
    }

    EXPECT_TRUE(found_override);
    EXPECT_FALSE(resolved.scenario.enable_patch_food_gradient_sensors);
    EXPECT_FALSE(brain.at("enable_patch_food_gradient_sensors").get<bool>());
}

TEST(ScenarioResolution, ImportedGenomeCohortEnvOverrideReachesProvenance) {
    ScopedEnv preset("SIM_PRESET", "patch_autonomous_strategy_no_scaffold");
    ScopedEnv import_path("EVOL_IMPORT_GENOME_COHORT", "output/cohorts/gen0.evgcohort");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());
    const auto json = nlohmann::json::parse(resolved.provenance.json);

    EXPECT_EQ(resolved.scenario.imported_genome_cohort.string(), "output/cohorts/gen0.evgcohort");
    EXPECT_EQ(json.at("scenario").at("evolution").at("imported_genome_cohort").get<std::string>(),
              "output/cohorts/gen0.evgcohort");
}

TEST(ScenarioResolution, MutationEnvOverridesReachProvenance) {
    ScopedEnv preset("SIM_PRESET", "patch_autonomous_strategy_validation");
    ScopedEnv struct_rate("EVOL_MUTATE_RATE_STRUCT", "0.03");
    ScopedEnv param_rate("EVOL_MUTATE_RATE_PARAM", "0.11");
    ScopedEnv sigma("EVOL_MUTATE_WEIGHT_SIGMA", "0.07");
    ScopedEnv rate_scale("EVOL_MUTATION_RATE_SCALE", "0.25");
    ScopedEnv sigma_scale("EVOL_MUTATION_SIGMA_SCALE", "0.4");

    const ResolvedScenario resolved = resolve_scenario(ScenarioRequest::from_environment());
    const auto json = nlohmann::json::parse(resolved.provenance.json);
    const auto& reproduction = json.at("scenario").at("reproduction");

    EXPECT_DOUBLE_EQ(resolved.scenario.reproduction.mutate_rate_struct, 0.03);
    EXPECT_DOUBLE_EQ(resolved.scenario.reproduction.mutate_rate_param, 0.11);
    EXPECT_DOUBLE_EQ(resolved.scenario.reproduction.weight_sigma, 0.07);
    EXPECT_DOUBLE_EQ(resolved.scenario.reproduction.mutation_rate_scale, 0.25);
    EXPECT_DOUBLE_EQ(resolved.scenario.reproduction.mutation_sigma_scale, 0.4);
    EXPECT_DOUBLE_EQ(reproduction.at("mutate_rate_struct").get<double>(), 0.03);
    EXPECT_DOUBLE_EQ(reproduction.at("mutate_rate_param").get<double>(), 0.11);
    EXPECT_DOUBLE_EQ(reproduction.at("weight_sigma").get<double>(), 0.07);
    EXPECT_DOUBLE_EQ(reproduction.at("mutation_rate_scale").get<double>(), 0.25);
    EXPECT_DOUBLE_EQ(reproduction.at("mutation_sigma_scale").get<double>(), 0.4);
}

TEST(ScenarioResolution, DiseaseDefaultsAndAllowlistedOverridesAreRecorded) {
    EXPECT_FALSE(make_registered_scenario("product_viewer").disease.enabled);
    EXPECT_FALSE(make_default_scenario().disease.enabled);
    ScopedEnv preset("SIM_PRESET", "product_viewer");
    ScopedEnv enabled("EVOL_DISEASE", "1");
    ScopedEnv margin("EVOL_DISEASE_CONTACT_MARGIN", "1.25");
    ScopedEnv cadence("EVOL_DISEASE_CADENCE_TICKS", "0");
    ScopedEnv spillover("EVOL_DISEASE_SPILLOVER_RATE", "nan");
    const auto result = resolve_scenario(ScenarioRequest::from_environment());
    EXPECT_TRUE(result.scenario.disease.enabled);
    EXPECT_DOUBLE_EQ(result.scenario.disease.contact_margin, 1.25);
    EXPECT_EQ(result.scenario.disease.cadence_ticks, 1U);
    EXPECT_DOUBLE_EQ(result.scenario.disease.spillover_rate, 0.0);
    EXPECT_FALSE(result.provenance.warnings.empty());
    const auto provenance = nlohmann::json::parse(result.provenance.json);
    EXPECT_DOUBLE_EQ(provenance["scenario"]["disease"]["contact_margin"].get<double>(), 1.25);
}

TEST(ScenarioResolution, ProductScenariosSeedAffinityBrainsAndLegacyStaysOptIn) {
    EXPECT_EQ(make_registered_scenario("default").initial_brain_kind, InitialBrainKind::Affinity);
    EXPECT_EQ(make_registered_scenario("product_viewer").initial_brain_kind, InitialBrainKind::Affinity);
    EXPECT_EQ(make_default_scenario().initial_brain_kind, InitialBrainKind::Any);
    EXPECT_EQ(make_registered_scenario("benchmark").initial_brain_kind, InitialBrainKind::Any);

    ScopedEnv preset("SIM_PRESET", "product_viewer");
    for (const auto& [value, kind] : {std::pair{"any", InitialBrainKind::Any}, std::pair{"mlp", InitialBrainKind::MLP},
                                      std::pair{"neat", InitialBrainKind::NEAT},
                                      std::pair{"evornn", InitialBrainKind::EvoRnn}}) {
        ScopedEnv brain("EVOL_INITIAL_BRAIN_KIND", value);
        EXPECT_EQ(resolve_scenario(ScenarioRequest::from_environment()).scenario.initial_brain_kind, kind) << value;
    }
}

TEST(ScenarioResolution, RejectsMalformedDiseaseControlsWithoutChangingDefaults) {
    ScopedEnv preset("SIM_PRESET", "product_viewer");
    ScopedEnv enabled("EVOL_DISEASE", "garbage");
    ScopedEnv growth("EVOL_DISEASE_GROWTH_RATE", "0.5junk");
    ScopedEnv count("EVOL_DISEASE_INITIAL_INFECTIONS", "-1");
    const auto result = resolve_scenario(ScenarioRequest::from_environment());
    EXPECT_FALSE(result.scenario.disease.enabled);
    EXPECT_DOUBLE_EQ(result.scenario.disease.growth_rate, DiseaseConfig{}.growth_rate);
    EXPECT_EQ(result.scenario.disease.initial_infections, DiseaseConfig{}.initial_infections);
    EXPECT_GE(result.provenance.warnings.size(), 3U);
}

TEST(ScenarioResolution, PredatorPreyBaselineSwitchesDefaultToCurrentBehaviour) {
    const SimulationScenario product = make_registered_scenario("product_viewer");
    EXPECT_FALSE(product.asexual_fallback);
    EXPECT_TRUE(product.cross_diet_mating);
    EXPECT_FALSE(product.predation_carnivore_prey);
    EXPECT_TRUE(product.carnivores_allowed);
    EXPECT_DOUBLE_EQ(product.environment.plants.initial_shoot_scale, 1.0);
    EXPECT_DOUBLE_EQ(product.environment.plants.initial_reserve_fill, 1.0);

    ScopedEnv preset("SIM_PRESET", "product_viewer");
    ScopedEnv no_carnivores("EVOL_ALLOW_CARNIVORES", "0");
    ScopedEnv shoot("EVOL_INITIAL_SHOOT_SCALE", "0.25");
    ScopedEnv reserve("EVOL_INITIAL_RESERVE_FILL", "0");
    ScopedEnv asexual("EVOL_ASEXUAL_FALLBACK", "1");
    ScopedEnv cross_diet("EVOL_CROSS_DIET_MATING", "0");
    ScopedEnv carnivore_prey("EVOL_PREDATION_CARNIVORE_PREY", "1");
    const auto result = resolve_scenario(ScenarioRequest::from_environment());
    EXPECT_TRUE(result.scenario.asexual_fallback);
    EXPECT_FALSE(result.scenario.cross_diet_mating);
    EXPECT_TRUE(result.scenario.predation_carnivore_prey);
    const auto tuning = nlohmann::json::parse(result.provenance.json).at("scenario").at("tuning");
    EXPECT_TRUE(tuning.at("asexual_fallback").get<bool>());
    EXPECT_FALSE(tuning.at("cross_diet_mating").get<bool>());
    EXPECT_TRUE(tuning.at("predation_carnivore_prey").get<bool>());
    EXPECT_FALSE(result.scenario.carnivores_allowed);
    EXPECT_FALSE(tuning.at("carnivores_allowed").get<bool>());
    EXPECT_DOUBLE_EQ(result.scenario.environment.plants.initial_shoot_scale, 0.25);
    EXPECT_DOUBLE_EQ(result.scenario.environment.plants.initial_reserve_fill, 0.0);
}

TEST(ScenarioResolution, SolarDayLengthOverrideDefaultsToPresetAndZeroDisablesTheCycle) {
    const SimulationScenario product = make_registered_scenario("product_viewer");
    EXPECT_DOUBLE_EQ(product.primary_production.solar_day_length_s, 600.0);

    ScopedEnv preset("SIM_PRESET", "product_viewer");
    {
        ScopedEnv day("EVOL_SOLAR_DAY_LENGTH_S", "120");
        const auto result = resolve_scenario(ScenarioRequest::from_environment());
        EXPECT_DOUBLE_EQ(result.scenario.primary_production.solar_day_length_s, 120.0);
        const auto production =
            nlohmann::json::parse(result.provenance.json).at("scenario").at("primary_production");
        EXPECT_DOUBLE_EQ(production.at("solar_day_length_s").get<double>(), 120.0);
    }
    ScopedEnv day("EVOL_SOLAR_DAY_LENGTH_S", "0");
    const auto result = resolve_scenario(ScenarioRequest::from_environment());
    EXPECT_DOUBLE_EQ(result.scenario.primary_production.solar_day_length_s, 0.0);
    EXPECT_DOUBLE_EQ(solar_daylight(result.scenario.primary_production, 300.0), 1.0);
}

}  // namespace evolution::sim
