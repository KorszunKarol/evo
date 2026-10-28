#include "evolution/sim/scenario_resolution.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace evolution::sim {

namespace {

using Json = nlohmann::json;

[[nodiscard]] std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

[[nodiscard]] bool bool_flag(std::string_view value) {
    const std::string normalized = lower(std::string(value));
    return normalized == "1" || normalized == "true" || normalized == "yes" || normalized == "on";
}

void warn(std::vector<ScenarioWarning>& warnings,
          std::string_view name,
          std::string_view value,
          std::string_view message) {
    warnings.push_back(ScenarioWarning{std::string(name), std::string(value), std::string(message)});
}

template <typename Func>
void parse_double(const ScenarioOverrideRecord& record,
                  std::vector<ScenarioWarning>& warnings,
                  Func&& apply) {
    try {
        apply(std::stod(record.value));
    } catch (...) {
        warn(warnings, record.name, record.value, "invalid floating point value");
    }
}

template <typename Func>
void parse_u64(const ScenarioOverrideRecord& record,
               std::vector<ScenarioWarning>& warnings,
               Func&& apply) {
    try {
        apply(std::stoull(record.value));
    } catch (...) {
        warn(warnings, record.name, record.value, "invalid unsigned integer value");
    }
}

template <typename Func>
void parse_u32(const ScenarioOverrideRecord& record,
               std::vector<ScenarioWarning>& warnings,
               Func&& apply) {
    parse_u64(record, warnings, [&](std::uint64_t value) {
        apply(static_cast<std::uint32_t>(value));
    });
}

void record(std::vector<ScenarioOverrideRecord>& applied, const ScenarioOverrideRecord& record) {
    applied.push_back(record);
}

void apply_raw_override(SimulationScenario& scenario,
                        const ScenarioOverrideRecord& r,
                        std::vector<ScenarioOverrideRecord>& applied,
                        std::vector<ScenarioWarning>& warnings) {
    const std::string& n = r.name;
    if (n == "EVOL_BASAL_SCALE") {
        parse_double(r, warnings, [&](double v) { scenario.basal_rate_scale = v; record(applied, r); });
    } else if (n == "EVOL_PLANT_GROWTH_SCALE") {
        parse_double(r, warnings, [&](double v) { scenario.plant_growth_scale = v; record(applied, r); });
    } else if (n == "EVOL_MAX_AGE") {
        parse_double(r, warnings, [&](double v) { scenario.max_age_seconds = v; record(applied, r); });
    } else if (n == "EVOL_STARTING_ENERGY_FRAC") {
        parse_double(r, warnings, [&](double v) {
            scenario.starting_energy_fraction = std::clamp(v, 0.05, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_FEEDING_RATE_SCALE") {
        parse_double(r, warnings, [&](double v) {
            scenario.feeding_rate_scale = std::clamp(v, 0.10, 8.0);
            record(applied, r);
        });
    } else if (n == "EVOL_FEEDING_MODE") {
        if (r.value == "legacy") {
            scenario.feeding_mode = FeedingMode::Legacy;
            record(applied, r);
        } else if (r.value == "snapshot_parity") {
            scenario.feeding_mode = FeedingMode::SnapshotParity;
            record(applied, r);
        } else if (r.value == "probabilistic") {
            scenario.feeding_mode = FeedingMode::ProbabilisticInteraction;
            record(applied, r);
        } else {
            warnings.push_back(ScenarioWarning{
                .name = r.name,
                .value = r.value,
                .message = "expected legacy, snapshot_parity, or probabilistic",
            });
        }
    } else if (n == "EVOL_REPRODUCTION_ENERGY_THRESHOLD_SCALE") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction_energy_threshold_scale = std::clamp(v, 0.10, 4.0);
            record(applied, r);
        });
    } else if (n == "EVOL_ASEXUAL_OFFSPRING_START_ENERGY_FRAC") {
        parse_double(r, warnings, [&](double v) {
            scenario.asexual_offspring_start_energy_fraction = std::clamp(v, 0.05, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_SEXUAL_OFFSPRING_START_ENERGY_FRAC") {
        parse_double(r, warnings, [&](double v) {
            scenario.sexual_offspring_start_energy_fraction = std::clamp(v, 0.05, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_HERITABLE_DIET") {
        scenario.heritable_diet = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_FORAGE_RADIUS") {
        parse_double(r, warnings, [&](double v) { scenario.forage_radius = v; record(applied, r); });
    } else if (n == "EVOL_MOVEMENT_MODEL") {
        const std::string mode = lower(r.value);
        if (mode == "legacy" || mode == "impulse" || mode == "legacy_impulse") {
            scenario.movement_model = MovementModel::LegacyImpulse;
            record(applied, r);
        } else if (mode == "locomotion_v1" || mode == "locomotion" || mode == "v1") {
            scenario.movement_model = MovementModel::LocomotionV1;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected legacy|locomotion_v1");
        }
    } else if (n == "EVOL_ENERGY_ECONOMY_MODE") {
        if (const auto mode = parse_energy_economy_mode(r.value)) {
            scenario.energy_economy_mode = *mode;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected legacy|v2_shadow|v2_active");
        }
    } else if (n == "EVOL_FORAGING_SCAFFOLD") {
        const std::string mode = lower(r.value);
        if (mode == "off" || mode == "brain_only") {
            scenario.brain_foraging = false;
            scenario.foraging_scaffold = BrainInferenceSystem::ForagingScaffoldMode::Off;
            scenario.motor_blend = 1.0;
            record(applied, r);
        } else if (mode == "input_only") {
            scenario.brain_foraging = true;
            scenario.foraging_scaffold = BrainInferenceSystem::ForagingScaffoldMode::InputOnly;
            scenario.motor_blend = 1.0;
            record(applied, r);
        } else if (mode == "soft" || mode == "soft_hint") {
            scenario.brain_foraging = true;
            scenario.foraging_scaffold = BrainInferenceSystem::ForagingScaffoldMode::SoftHint;
            scenario.motor_blend = std::max(scenario.motor_blend, 0.65);
            record(applied, r);
        } else if (mode == "full" || mode == "full_override") {
            scenario.brain_foraging = true;
            scenario.foraging_scaffold = BrainInferenceSystem::ForagingScaffoldMode::FullOverride;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected off|input_only|soft|full");
        }
    } else if (n == "EVOL_WATER_MOVEMENT_SCAFFOLD") {
        const std::string mode = lower(r.value);
        if (mode == "off" || mode == "none" || mode == "input_only") {
            scenario.water_movement_scaffold = BrainInferenceSystem::ForagingScaffoldMode::Off;
            record(applied, r);
        } else if (mode == "soft" || mode == "soft_hint") {
            scenario.water_movement_scaffold = BrainInferenceSystem::ForagingScaffoldMode::SoftHint;
            record(applied, r);
        } else if (mode == "full" || mode == "full_override") {
            scenario.water_movement_scaffold = BrainInferenceSystem::ForagingScaffoldMode::FullOverride;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected off|input_only|soft|full");
        }
    } else if (n == "EVOL_INITIAL_BRAIN_KIND") {
        const std::string kind = lower(r.value);
        if (kind == "any" || kind == "mixed") {
            scenario.initial_brain_kind = InitialBrainKind::Any;
            record(applied, r);
        } else if (kind == "mlp") {
            scenario.initial_brain_kind = InitialBrainKind::MLP;
            record(applied, r);
        } else if (kind == "neat") {
            scenario.initial_brain_kind = InitialBrainKind::NEAT;
            record(applied, r);
        } else if (kind == "evornn" || kind == "rnn") {
            scenario.initial_brain_kind = InitialBrainKind::EvoRnn;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected any|mlp|neat|evornn");
        }
    } else if (n == "EVOL_MUTATE_RATE_STRUCT") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction.mutate_rate_struct = std::clamp(v, 0.0, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_MUTATE_RATE_PARAM") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction.mutate_rate_param = std::clamp(v, 0.0, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_MUTATE_WEIGHT_SIGMA") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction.weight_sigma = std::max(0.0, v);
            record(applied, r);
        });
    } else if (n == "EVOL_MUTATION_RATE_SCALE") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction.mutation_rate_scale = std::clamp(v, 0.0, 4.0);
            record(applied, r);
        });
    } else if (n == "EVOL_MUTATION_SIGMA_SCALE") {
        parse_double(r, warnings, [&](double v) {
            scenario.reproduction.mutation_sigma_scale = std::clamp(v, 0.0, 4.0);
            record(applied, r);
        });
    } else if (n == "SIM_TERRAIN_SIZE") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            const auto size = std::max<std::size_t>(8, static_cast<std::size_t>(v));
            scenario.environment.terrain.width_cells = static_cast<int>(size);
            scenario.environment.terrain.height_cells = static_cast<int>(size);
            record(applied, r);
        });
    } else if (n == "SIM_TERRAIN_WIDTH") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.environment.terrain.width_cells = static_cast<int>(std::max<std::size_t>(8, static_cast<std::size_t>(v)));
            record(applied, r);
        });
    } else if (n == "SIM_TERRAIN_HEIGHT") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.environment.terrain.height_cells = static_cast<int>(std::max<std::size_t>(8, static_cast<std::size_t>(v)));
            record(applied, r);
        });
    } else if (n == "SIM_INITIAL_POPULATION") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.initial_population = static_cast<std::size_t>(v); record(applied, r); });
    } else if (n == "SIM_INITIAL_PLANTS") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.environment.plants.initial_count = static_cast<std::size_t>(v); record(applied, r); });
    } else if (n == "SIM_PLANT_PATCH_COUNT") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.environment.plants.patch_count = v; record(applied, r); });
    } else if (n == "SIM_PLANT_PATCH_RADIUS") {
        parse_double(r, warnings, [&](double v) { scenario.environment.plants.patch_radius = std::max(0.1, v); record(applied, r); });
    } else if (n == "SIM_PLANT_PATCH_SPECIES") {
        std::vector<std::uint8_t> species;
        std::stringstream ss(r.value);
        std::string token;
        while (std::getline(ss, token, ',')) {
            if (token.empty()) {
                continue;
            }
            try {
                species.push_back(static_cast<std::uint8_t>(std::stoul(token)));
            } catch (...) {
                warn(warnings, n, token, "invalid plant patch species token");
            }
        }
        if (!species.empty()) {
            scenario.environment.plants.patch_species_ids = std::move(species);
            record(applied, r);
        }
    } else if (n == "EVOL_NICHE_COMPETITION_ALPHA") {
        parse_double(r, warnings, [&](double v) { scenario.niche_competition_alpha = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_PATCH_MEMORY") {
        scenario.enable_personal_patch_memory = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_OPTION_PERSISTENCE") {
        scenario.enable_option_persistence = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_GENOME_SEED") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.genome_seed = v; record(applied, r); });
    } else if (n == "EVOL_REPRODUCTION_SEED") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.reproduction_seed = v; record(applied, r); });
    } else if (n == "SIM_TERRAIN_SEED") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.environment.terrain.seed = v; record(applied, r); });
    } else if (n == "SIM_BIOME_SEED") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.environment.biome.seed = v; record(applied, r); });
    } else if (n == "SIM_WATER_SEED") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.environment.water.seed = v; record(applied, r); });
    } else if (n == "SIM_PLANT_SEED") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.environment.plants.seed = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_MODE") {
        const std::string mode = lower(r.value);
        if (mode == "off") {
            scenario.ecological_selection.mode = EcologicalSelectionMode::Off;
            record(applied, r);
        } else if (mode == "shadow") {
            scenario.ecological_selection.mode = EcologicalSelectionMode::Shadow;
            record(applied, r);
        } else if (mode == "active") {
            scenario.ecological_selection.mode = EcologicalSelectionMode::Active;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected off|shadow|active");
        }
    } else if (n == "EVOL_SELECTION_ALPHA") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.alpha = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_FOUNDER_DIVERSITY_GAMMA") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.founder_diversity_gamma = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_FOUNDER_DOMINANCE_TARGET") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.founder_dominance_target = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_RARITY_BETA") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.rarity_beta = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_COMMON_NICHE_PENALTY") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.common_niche_penalty = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_ALIGNMENT_GAMMA") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.alignment_gamma = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_DAMAGE_TO_ENERGY") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.damage_to_energy_weight = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_MIN_AGE") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.min_selection_age_s = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_MIN_FEEDING_EVENTS") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.ecological_selection.min_feeding_events_for_score = v; record(applied, r); });
    } else if (n == "EVOL_SELECTION_OFFSPRING_CREDIT_AGE") {
        parse_double(r, warnings, [&](double v) { scenario.ecological_selection.offspring_credit_age_s = v; record(applied, r); });
    } else if (n == "SIM_PLANT_SOFT_CAPACITY") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.population.plant_soft_capacity = static_cast<std::size_t>(v); record(applied, r); });
    } else if (n == "SIM_PLANT_HIGH_PRESSURE_CAPACITY") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.population.plant_high_pressure_capacity = static_cast<std::size_t>(v); record(applied, r); });
    } else if (n == "SIM_OUTPUT_DIR") {
        scenario.telemetry.output_dir = r.value;
        record(applied, r);
    } else if (n == "SIM_RUN_ID") {
        scenario.telemetry.run_id = r.value;
        record(applied, r);
    } else if (n == "SIM_TELEMETRY_BRAIN_SAMPLE_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.brain_trace_sample_rate = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.movement_trace_sample_rate = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.telemetry.flush_interval_ticks = v; record(applied, r); });
    } else if (n == "SIM_TELEMETRY_PROFILE") {
        const std::string mode = lower(r.value);
        if (mode == "off") {
            scenario.telemetry.profile = TelemetryProfile::Off;
            scenario.telemetry.enabled = false;
            record(applied, r);
        } else if (mode == "summary") {
            scenario.telemetry.enabled = true;
            scenario.telemetry.profile = TelemetryProfile::Summary;
            record(applied, r);
        } else if (mode == "lean") {
            scenario.telemetry.enabled = true;
            scenario.telemetry.profile = TelemetryProfile::Lean;
            record(applied, r);
        } else if (mode == "sampled") {
            scenario.telemetry.enabled = true;
            scenario.telemetry.profile = TelemetryProfile::Sampled;
            record(applied, r);
        } else if (mode == "standard") {
            scenario.telemetry.enabled = true;
            scenario.telemetry.profile = TelemetryProfile::Standard;
            record(applied, r);
        } else if (mode == "forensic") {
            scenario.telemetry.enabled = true;
            scenario.telemetry.profile = TelemetryProfile::Forensic;
            record(applied, r);
        } else {
            warn(warnings, n, r.value, "expected off|summary|lean|sampled|standard|forensic");
        }
    } else if (n == "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.debug_event_sample_rate = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.feeding_event_sample_rate = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.rare_event_competition_threshold = std::max(0.0, v); record(applied, r); });
    } else if (n == "SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD") {
        parse_double(r, warnings, [&](double v) { scenario.telemetry.rare_event_damage_threshold = std::max(0.0, v); record(applied, r); });
    } else if (n == "SIM_SPECIES_INDEX_MAX_GENOMES_PER_TICK") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.species_index_max_genomes_per_tick = static_cast<std::size_t>(v);
            record(applied, r);
        });
    } else if (n == "EVOL_VISION_INTERVAL_TICKS") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.vision_interval_ticks = std::max<std::uint32_t>(1, v); record(applied, r); });
    } else if (n == "EVOL_BRAIN_INTERVAL_TICKS") {
        parse_u32(r, warnings, [&](std::uint32_t v) { scenario.brain_interval_ticks = std::max<std::uint32_t>(1, v); record(applied, r); });
    } else if (n == "EVOL_MAX_PERCEPTION_AGE_S") {
        parse_double(r, warnings, [&](double v) { scenario.max_perception_age_s = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_MEMORY_ENABLED") {
        scenario.ecological_memory.enabled = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_MEMORY_CELL_SIZE") {
        parse_double(r, warnings, [&](double v) {
            scenario.ecological_memory.cell_size = std::max(0.1, v);
            scenario.ecological_memory.width_cells = 0;
            scenario.ecological_memory.height_cells = 0;
            record(applied, r);
        });
    } else if (n == "EVOL_MEMORY_TELEMETRY_INTERVAL_TICKS") {
        parse_u64(r, warnings, [&](std::uint64_t v) { scenario.ecological_memory.telemetry_interval_ticks = std::max<std::uint64_t>(1, v); record(applied, r); });
    } else if (n == "EVOL_MEMORY_RANDOM_FIELD") {
        scenario.ecological_memory.randomize_perception_samples = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_MEMORY_INFLUENCE_SCALE") {
        parse_double(r, warnings, [&](double v) {
            const double scale = std::clamp(v, 0.0, 4.0);
            scenario.ecological_memory.perception_influence *= scale;
            scenario.ecological_memory.plant_growth_influence *= scale;
            scenario.ecological_memory.behavior_influence *= scale;
            record(applied, r);
        });
    } else if (n == "EVOL_WATER_ECOLOGY") {
        scenario.water_ecology.enabled = bool_flag(r.value);
        scenario.water_ecology.creature_hydration.enabled = scenario.water_ecology.enabled;
        scenario.water_ecology.plant_water.enabled = scenario.water_ecology.enabled;
        record(applied, r);
    } else if (n == "EVOL_HYDRATION_ENABLED") {
        scenario.water_ecology.enabled = true;
        scenario.water_ecology.creature_hydration.enabled = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PLANT_WATER_ENABLED") {
        scenario.water_ecology.enabled = true;
        scenario.water_ecology.plant_water.enabled = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_THIRST_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.basal_thirst_rate = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_DRINK_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.drink_rate = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_DRINK_REACH") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.drink_reach = std::max(0.1, v); record(applied, r); });
    } else if (n == "EVOL_DRINK_THRESHOLD") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.drink_threshold = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "EVOL_CRITICAL_THIRST_THRESHOLD") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.critical_threshold = std::clamp(v, 0.0, 1.0); record(applied, r); });
    } else if (n == "EVOL_DEHYDRATION_ENERGY_DRAIN") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.dehydration_energy_drain = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_DEHYDRATION_DAMAGE_RATE") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.dehydration_damage_rate = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_LETHAL_DRY_TIME") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.creature_hydration.lethal_dry_time_s = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_SOIL_WATER_REGEN") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.plant_water.rain_regen_rate = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_SOIL_WATER_EVAPORATION") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.plant_water.evaporation_rate = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_SOIL_WATER_INTERVAL_TICKS") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.water_ecology.plant_water.soil_update_interval_ticks =
                static_cast<std::uint32_t>(std::clamp<std::uint64_t>(v, 1, 1024));
            record(applied, r);
        });
    } else if (n == "EVOL_PLANT_WATER_UPTAKE") {
        parse_double(r, warnings, [&](double v) { scenario.water_ecology.plant_water.plant_uptake_per_growth = std::max(0.0, v); record(applied, r); });
    } else if (n == "EVOL_PATCH_ECOLOGY") {
        scenario.patch_ecology.enabled = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_ECOLOGY_EFFECTS") {
        const bool enabled = bool_flag(r.value);
        scenario.patch_ecology.affect_plant_growth = enabled;
        scenario.patch_ecology.affect_plant_seeding = enabled;
        record(applied, r);
    } else if (n == "EVOL_PATCH_ABLATION") {
        const std::string value = r.value;
        auto has_token = [&](std::string_view token) {
            std::size_t start = 0;
            while (start <= value.size()) {
                const std::size_t comma = value.find(',', start);
                const std::string_view part(value.data() + start,
                                            (comma == std::string::npos ? value.size() : comma) - start);
                if (part == token) {
                    return true;
                }
                if (comma == std::string::npos) {
                    break;
                }
                start = comma + 1;
            }
            return false;
        };
        if (has_token("no_depletion")) scenario.patch_ecology.enable_depletion = false;
        if (has_token("no_recovery_lag")) scenario.patch_ecology.enable_recovery_lag = false;
        if (has_token("no_succession_stage")) scenario.patch_ecology.enable_succession_stage = false;
        if (has_token("no_corpse_nutrients")) scenario.patch_ecology.enable_corpse_nutrients = false;
        if (has_token("no_patch_sensors")) scenario.enable_patch_sensors = false;
        if (has_token("no_patch_food_gradient_sensors")) scenario.enable_patch_food_gradient_sensors = false;
        if (has_token("no_food_payoff_sensors")) scenario.enable_food_payoff_sensors = false;
        if (has_token("no_personal_patch_memory")) scenario.enable_personal_patch_memory = false;
        if (has_token("no_plant_defense_costs")) scenario.enable_plant_defense_costs = false;
        if (has_token("no_reproduction_density_gate")) scenario.enable_reproduction_density_gate = false;
        record(applied, r);
    } else if (n == "EVOL_PATCH_DEPLETION") {
        scenario.patch_ecology.enable_depletion = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_RECOVERY_LAG") {
        scenario.patch_ecology.enable_recovery_lag = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_SUCCESSION_STAGE") {
        scenario.patch_ecology.enable_succession_stage = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_CORPSE_NUTRIENTS") {
        scenario.patch_ecology.enable_corpse_nutrients = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_SENSORS") {
        scenario.enable_patch_sensors = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PATCH_FOOD_GRADIENT_SENSORS") {
        scenario.enable_patch_food_gradient_sensors = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_FOOD_PAYOFF_SENSORS") {
        scenario.enable_food_payoff_sensors = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_PLANT_DEFENSE_COSTS") {
        scenario.enable_plant_defense_costs = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_REPRODUCTION_DENSITY_GATE") {
        scenario.enable_reproduction_density_gate = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS") {
        parse_u32(r, warnings, [&](std::uint32_t v) {
            scenario.min_successful_feeds_for_reproduction = v;
            record(applied, r);
        });
    } else if (n == "EVOL_REPRODUCTION_MIN_RECENT_SUCCESSFUL_FEEDS") {
        parse_u32(r, warnings, [&](std::uint32_t v) {
            scenario.min_recent_successful_feeds_for_reproduction = v;
            record(applied, r);
        });
    } else if (n == "EVOL_REPRODUCTION_SUCCESSFUL_FEED_WINDOW_TICKS") {
        parse_u32(r, warnings, [&](std::uint32_t v) {
            scenario.successful_feed_window_ticks = v;
            record(applied, r);
        });
    } else if (n == "EVOL_REPRODUCTION_REQUIRE_BRAIN_FEEDS") {
        scenario.require_brain_attributed_feeds_for_reproduction = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_FREEZE_EVOLUTION") {
        scenario.freeze_evolution = bool_flag(r.value);
        record(applied, r);
    } else if (n == "EVOL_IMPORT_GENOME_COHORT") {
        scenario.imported_genome_cohort = r.value;
        record(applied, r);
    } else if (n == "EVOL_PREDATION_LOCOMOTION_PURSUIT_BLEND") {
        parse_double(r, warnings, [&](double v) {
            scenario.predation_locomotion_pursuit_blend = std::clamp(v, 0.0, 1.0);
            record(applied, r);
        });
    } else if (n == "EVOL_PATCH_CELL_SIZE") {
        parse_double(r, warnings, [&](double v) {
            scenario.patch_ecology.cell_size = std::max(0.5, v);
            scenario.patch_ecology.width_cells = 0;
            scenario.patch_ecology.height_cells = 0;
            record(applied, r);
        });
    } else if (n == "EVOL_PATCH_TELEMETRY_INTERVAL_TICKS") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.patch_ecology.telemetry_interval_ticks = static_cast<std::uint32_t>(std::max<std::uint64_t>(1, v));
            record(applied, r);
        });
    } else if (n == "EVOL_PATCH_TELEMETRY_TOP_N") {
        parse_u64(r, warnings, [&](std::uint64_t v) {
            scenario.patch_ecology.telemetry_top_patch_count = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(v, 1, 4096));
            record(applied, r);
        });
    }
}

[[nodiscard]] Json records_json(const std::vector<ScenarioOverrideRecord>& records) {
    Json out = Json::array();
    for (const ScenarioOverrideRecord& r : records) {
        out.push_back({{"name", r.name}, {"value", r.value}, {"source", r.source}});
    }
    return out;
}

[[nodiscard]] Json warnings_json(const std::vector<ScenarioWarning>& warnings) {
    Json out = Json::array();
    for (const ScenarioWarning& w : warnings) {
        out.push_back({{"name", w.name}, {"value", w.value}, {"message", w.message}});
    }
    return out;
}

[[nodiscard]] std::string_view to_string(InitialBrainKind kind) noexcept {
    switch (kind) {
        case InitialBrainKind::Any: return "any";
        case InitialBrainKind::MLP: return "mlp";
        case InitialBrainKind::NEAT: return "neat";
        case InitialBrainKind::EvoRnn: return "evornn";
    }
    return "any";
}

[[nodiscard]] std::string_view to_string(MovementModel model) noexcept {
    switch (model) {
        case MovementModel::LegacyImpulse: return "legacy_impulse";
        case MovementModel::LocomotionV1: return "locomotion_v1";
    }
    return "legacy_impulse";
}

[[nodiscard]] std::string_view to_string(BrainInferenceSystem::ForagingScaffoldMode mode) noexcept {
    switch (mode) {
        case BrainInferenceSystem::ForagingScaffoldMode::Off: return "off";
        case BrainInferenceSystem::ForagingScaffoldMode::InputOnly: return "input_only";
        case BrainInferenceSystem::ForagingScaffoldMode::SoftHint: return "soft_hint";
        case BrainInferenceSystem::ForagingScaffoldMode::FullOverride: return "full_override";
    }
    return "off";
}

[[nodiscard]] std::string_view to_string(EcologicalSelectionMode mode) noexcept {
    switch (mode) {
        case EcologicalSelectionMode::Off: return "off";
        case EcologicalSelectionMode::Shadow: return "shadow";
        case EcologicalSelectionMode::Active: return "active";
    }
    return "active";
}

[[nodiscard]] Json scenario_summary_json(const SimulationScenario& s) {
    return Json{
        {"environment", {
            {"terrain", {{"width_cells", s.environment.terrain.width_cells}, {"height_cells", s.environment.terrain.height_cells}, {"cell_size", s.environment.terrain.cell_size}, {"seed", s.environment.terrain.seed}}},
            {"soil", {{"width_cells", s.environment.soil.width_cells}, {"height_cells", s.environment.soil.height_cells}, {"cell_size", s.environment.soil.cell_size}, {"max_nutrient", s.environment.soil.max_nutrient}, {"diffusion_rate", s.environment.soil.diffusion_rate}, {"regeneration_rate", s.environment.soil.regeneration_rate}, {"baseline_nutrient", s.environment.soil.baseline_nutrient}}},
            {"biome", {{"width_cells", s.environment.biome.width_cells}, {"height_cells", s.environment.biome.height_cells}, {"seed", s.environment.biome.seed}, {"biome_count", s.environment.biome.biome_count}, {"base_frequency", s.environment.biome.base_frequency}, {"elevation_bias", s.environment.biome.elevation_bias}}},
            {"water", {{"width_cells", s.environment.water.width_cells}, {"height_cells", s.environment.water.height_cells}, {"seed", s.environment.water.seed}, {"water_level_percentile", s.environment.water.water_level_percentile}, {"min_flow_accumulation", s.environment.water.min_flow_accumulation}, {"river_depth_scale", s.environment.water.river_depth_scale}, {"river_width_sigma", s.environment.water.river_width_sigma}, {"shore_band_max", s.environment.water.shore_band_max}}},
            {"plants", {{"initial_count", s.environment.plants.initial_count}, {"min_initial_energy", s.environment.plants.min_initial_energy}, {"max_initial_energy", s.environment.plants.max_initial_energy}, {"seed", s.environment.plants.seed}, {"patch_count", s.environment.plants.patch_count}, {"patch_radius", s.environment.plants.patch_radius}, {"patch_species_ids", s.environment.plants.patch_species_ids}}},
        }},
        {"population", {{"initial_population", s.initial_population}, {"monitoring_enabled", s.enable_population_system}, {"control_enabled", s.enable_population_control}, {"min_viable_population", s.population.min_viable_population}, {"max_carry_capacity", s.population.max_carry_capacity}, {"hard_cap", s.population.hard_cap}, {"target_cap", s.population.target_cap}, {"plant_soft_capacity", s.population.plant_soft_capacity}, {"plant_high_pressure_capacity", s.population.plant_high_pressure_capacity}}},
        {"seeds", {{"genome_seed", s.genome_seed}, {"reproduction_seed", s.reproduction_seed}, {"terrain_seed", s.environment.terrain.seed}, {"biome_seed", s.environment.biome.seed}, {"water_seed", s.environment.water.seed}, {"plant_seed", s.environment.plants.seed}}},
        {"evolution", {{"freeze_evolution", s.freeze_evolution}, {"imported_genome_cohort", s.imported_genome_cohort.string()}, {"energy_economy_mode", to_string(s.energy_economy_mode)}}},
        {"primary_production", {{"model", "npp"}, {"solar_day_length_s", s.primary_production.solar_day_length_s}, {"minimum_light_fraction", s.primary_production.minimum_light_fraction}, {"nitrogen_per_energy", s.primary_production.nitrogen_per_energy}, {"nitrogen_half_saturation", s.primary_production.nitrogen_half_saturation}, {"plant_development_enabled", s.primary_production.plant_development_enabled}}},
        {"tuning", {{"basal_rate_scale", s.basal_rate_scale}, {"plant_growth_scale", s.plant_growth_scale}, {"max_age_seconds", s.max_age_seconds}, {"starting_energy_fraction", s.starting_energy_fraction}, {"feeding_rate_scale", s.feeding_rate_scale}, {"reproduction_energy_threshold_scale", s.reproduction_energy_threshold_scale}, {"asexual_offspring_start_energy_fraction", s.asexual_offspring_start_energy_fraction}, {"sexual_offspring_start_energy_fraction", s.sexual_offspring_start_energy_fraction}, {"heritable_diet", s.heritable_diet}, {"morphology_neutral", s.morphology_neutral}, {"forage_radius", s.forage_radius}, {"niche_competition_alpha", s.niche_competition_alpha}, {"predation_damage_scale", s.predation_damage_scale}, {"predation_conversion_efficiency_scale", s.predation_conversion_efficiency_scale}, {"pursuit_timeout_scale", s.pursuit_timeout_scale}, {"attack_cooldown_scale", s.attack_cooldown_scale}, {"predation_locomotion_pursuit_blend", s.predation_locomotion_pursuit_blend}}},
        {"brain_and_movement", {{"initial_brain_kind", to_string(s.initial_brain_kind)}, {"movement_model", to_string(s.movement_model)}, {"brain_foraging", s.brain_foraging}, {"foraging_scaffold", to_string(s.foraging_scaffold)}, {"water_movement_scaffold", to_string(s.water_movement_scaffold)}, {"motor_blend", s.motor_blend}, {"vision_interval_ticks", s.vision_interval_ticks}, {"brain_interval_ticks", s.brain_interval_ticks}, {"max_perception_age_s", s.max_perception_age_s}, {"enable_personal_patch_memory", s.enable_personal_patch_memory}, {"enable_option_persistence", s.enable_option_persistence}, {"enable_patch_sensors", s.enable_patch_sensors}, {"enable_patch_food_gradient_sensors", s.enable_patch_food_gradient_sensors}, {"enable_food_payoff_sensors", s.enable_food_payoff_sensors}}},
        {"ecological_selection", {{"mode", to_string(s.ecological_selection.mode)}, {"alpha", s.ecological_selection.alpha}, {"founder_diversity_gamma", s.ecological_selection.founder_diversity_gamma}, {"founder_dominance_target", s.ecological_selection.founder_dominance_target}, {"rarity_beta", s.ecological_selection.rarity_beta}, {"common_niche_penalty", s.ecological_selection.common_niche_penalty}, {"alignment_gamma", s.ecological_selection.alignment_gamma}, {"damage_to_energy_weight", s.ecological_selection.damage_to_energy_weight}, {"min_selection_age_s", s.ecological_selection.min_selection_age_s}, {"min_feeding_events_for_score", s.ecological_selection.min_feeding_events_for_score}, {"offspring_credit_age_s", s.ecological_selection.offspring_credit_age_s}}},
        {"ecological_memory", {{"enabled", s.ecological_memory.enabled}, {"width_cells", s.ecological_memory.width_cells}, {"height_cells", s.ecological_memory.height_cells}, {"cell_size", s.ecological_memory.cell_size}, {"perception_influence", s.ecological_memory.perception_influence}, {"plant_growth_influence", s.ecological_memory.plant_growth_influence}, {"behavior_influence", s.ecological_memory.behavior_influence}, {"randomize_perception_samples", s.ecological_memory.randomize_perception_samples}, {"random_field_seed", s.ecological_memory.random_field_seed}, {"telemetry_interval_ticks", s.ecological_memory.telemetry_interval_ticks}}},
        {"patch_ecology", {{"enabled", s.patch_ecology.enabled}, {"enable_canopy_competition", s.patch_ecology.enable_canopy_competition}, {"affect_plant_growth", s.patch_ecology.affect_plant_growth}, {"affect_plant_seeding", s.patch_ecology.affect_plant_seeding}, {"enable_depletion", s.patch_ecology.enable_depletion}, {"enable_recovery_lag", s.patch_ecology.enable_recovery_lag}, {"enable_succession_stage", s.patch_ecology.enable_succession_stage}, {"enable_corpse_nutrients", s.patch_ecology.enable_corpse_nutrients}, {"enable_plant_defense_costs", s.enable_plant_defense_costs}, {"enable_reproduction_density_gate", s.enable_reproduction_density_gate}, {"width_cells", s.patch_ecology.width_cells}, {"height_cells", s.patch_ecology.height_cells}, {"cell_size", s.patch_ecology.cell_size}, {"carrying_capacity_per_patch", s.patch_ecology.carrying_capacity_per_patch}, {"telemetry_interval_ticks", s.patch_ecology.telemetry_interval_ticks}, {"telemetry_top_patch_count", s.patch_ecology.telemetry_top_patch_count}}},
        {"water_ecology", {{"enabled", s.water_ecology.enabled}, {"telemetry_interval_ticks", s.water_ecology.telemetry_interval_ticks}, {"creature_hydration", {{"enabled", s.water_ecology.creature_hydration.enabled}, {"max_water", s.water_ecology.creature_hydration.max_water}, {"basal_thirst_rate", s.water_ecology.creature_hydration.basal_thirst_rate}, {"movement_thirst_scale", s.water_ecology.creature_hydration.movement_thirst_scale}, {"drink_reach", s.water_ecology.creature_hydration.drink_reach}, {"drink_rate", s.water_ecology.creature_hydration.drink_rate}, {"drink_threshold", s.water_ecology.creature_hydration.drink_threshold}, {"critical_threshold", s.water_ecology.creature_hydration.critical_threshold}, {"dehydration_energy_drain", s.water_ecology.creature_hydration.dehydration_energy_drain}, {"dehydration_damage_rate", s.water_ecology.creature_hydration.dehydration_damage_rate}, {"lethal_dry_time_s", s.water_ecology.creature_hydration.lethal_dry_time_s}}}, {"plant_water", {{"enabled", s.water_ecology.plant_water.enabled}, {"soil_water_max", s.water_ecology.plant_water.soil_water_max}, {"shore_recharge_radius", s.water_ecology.plant_water.shore_recharge_radius}, {"rain_regen_rate", s.water_ecology.plant_water.rain_regen_rate}, {"evaporation_rate", s.water_ecology.plant_water.evaporation_rate}, {"soil_update_interval_ticks", s.water_ecology.plant_water.soil_update_interval_ticks}, {"plant_uptake_per_growth", s.water_ecology.plant_water.plant_uptake_per_growth}, {"min_growth_multiplier", s.water_ecology.plant_water.min_growth_multiplier}, {"max_growth_multiplier", s.water_ecology.plant_water.max_growth_multiplier}, {"drought_stress_threshold", s.water_ecology.plant_water.drought_stress_threshold}, {"lethal_stress_time_s", s.water_ecology.plant_water.lethal_stress_time_s}}}}},
        {"telemetry", {{"enabled", s.telemetry.enabled}, {"profile", to_string(s.telemetry.profile)}, {"output_dir", s.telemetry.output_dir.string()}, {"run_id", s.telemetry.run_id}, {"brain_trace_sample_rate", s.telemetry.brain_trace_sample_rate}, {"movement_trace_sample_rate", s.telemetry.movement_trace_sample_rate}, {"debug_event_sample_rate", s.telemetry.debug_event_sample_rate}, {"feeding_event_sample_rate", s.telemetry.feeding_event_sample_rate}, {"flush_interval_ticks", s.telemetry.flush_interval_ticks}, {"runtime_metrics_enabled", s.telemetry.runtime_metrics_enabled}}},
        {"reproduction", {{"mutate_rate_struct", s.reproduction.mutate_rate_struct}, {"mutate_rate_param", s.reproduction.mutate_rate_param}, {"weight_sigma", s.reproduction.weight_sigma}, {"mutation_rate_scale", s.reproduction.mutation_rate_scale}, {"mutation_sigma_scale", s.reproduction.mutation_sigma_scale}, {"neat_excess_weight", s.reproduction.neat_excess_weight}, {"neat_disjoint_weight", s.reproduction.neat_disjoint_weight}, {"neat_weight_diff_weight", s.reproduction.neat_weight_diff_weight}, {"neat_body_weight", s.reproduction.neat_body_weight}, {"min_successful_feeds_for_reproduction", s.min_successful_feeds_for_reproduction}, {"min_recent_successful_feeds_for_reproduction", s.min_recent_successful_feeds_for_reproduction}, {"successful_feed_window_ticks", s.successful_feed_window_ticks}, {"require_brain_attributed_feeds_for_reproduction", s.require_brain_attributed_feeds_for_reproduction}}},
    };
}

}  // namespace

ScenarioRequest ScenarioRequest::from_environment() {
    ScenarioRequest request{};
    if (const char* preset = std::getenv("SIM_PRESET"); preset != nullptr && *preset != '\0') {
        request.scenario_name = preset;
    }
    constexpr std::string_view kEnvNames[] = {
        "EVOL_BASAL_SCALE", "EVOL_PLANT_GROWTH_SCALE", "EVOL_MAX_AGE", "EVOL_STARTING_ENERGY_FRAC",
        "EVOL_ENERGY_ECONOMY_MODE",
        "EVOL_HERITABLE_DIET", "EVOL_FORAGE_RADIUS", "EVOL_MOVEMENT_MODEL", "EVOL_FORAGING_SCAFFOLD",
        "EVOL_WATER_MOVEMENT_SCAFFOLD", "EVOL_INITIAL_BRAIN_KIND", "SIM_TERRAIN_SIZE", "SIM_TERRAIN_WIDTH",
        "EVOL_MUTATE_RATE_STRUCT", "EVOL_MUTATE_RATE_PARAM", "EVOL_MUTATE_WEIGHT_SIGMA",
        "EVOL_MUTATION_RATE_SCALE", "EVOL_MUTATION_SIGMA_SCALE",
        "SIM_TERRAIN_HEIGHT", "SIM_INITIAL_POPULATION", "SIM_INITIAL_PLANTS", "SIM_PLANT_PATCH_COUNT",
        "SIM_PLANT_PATCH_RADIUS", "SIM_PLANT_PATCH_SPECIES", "EVOL_NICHE_COMPETITION_ALPHA",
        "EVOL_PATCH_MEMORY", "EVOL_OPTION_PERSISTENCE", "EVOL_GENOME_SEED", "EVOL_REPRODUCTION_SEED",
        "SIM_TERRAIN_SEED", "SIM_BIOME_SEED", "SIM_WATER_SEED", "SIM_PLANT_SEED", "EVOL_FEEDING_RATE_SCALE",
        "EVOL_REPRODUCTION_ENERGY_THRESHOLD_SCALE", "EVOL_ASEXUAL_OFFSPRING_START_ENERGY_FRAC",
        "EVOL_SEXUAL_OFFSPRING_START_ENERGY_FRAC",
        "EVOL_SELECTION_MODE", "EVOL_FEEDING_MODE",
        "EVOL_SELECTION_ALPHA", "EVOL_SELECTION_FOUNDER_DIVERSITY_GAMMA", "EVOL_SELECTION_FOUNDER_DOMINANCE_TARGET",
        "EVOL_SELECTION_RARITY_BETA", "EVOL_SELECTION_COMMON_NICHE_PENALTY", "EVOL_SELECTION_ALIGNMENT_GAMMA",
        "EVOL_SELECTION_DAMAGE_TO_ENERGY", "EVOL_SELECTION_MIN_AGE", "EVOL_SELECTION_MIN_FEEDING_EVENTS",
        "EVOL_SELECTION_OFFSPRING_CREDIT_AGE", "SIM_PLANT_SOFT_CAPACITY", "SIM_PLANT_HIGH_PRESSURE_CAPACITY",
        "SIM_OUTPUT_DIR", "SIM_RUN_ID", "SIM_TELEMETRY_BRAIN_SAMPLE_RATE", "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE",
        "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS", "SIM_TELEMETRY_PROFILE", "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE",
        "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE", "SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD",
        "SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD", "SIM_SPECIES_INDEX_MAX_GENOMES_PER_TICK",
        "EVOL_VISION_INTERVAL_TICKS", "EVOL_BRAIN_INTERVAL_TICKS", "EVOL_MAX_PERCEPTION_AGE_S",
        "EVOL_MEMORY_ENABLED", "EVOL_MEMORY_CELL_SIZE",
        "EVOL_MEMORY_TELEMETRY_INTERVAL_TICKS", "EVOL_MEMORY_RANDOM_FIELD", "EVOL_MEMORY_INFLUENCE_SCALE",
        "EVOL_WATER_ECOLOGY", "EVOL_HYDRATION_ENABLED", "EVOL_PLANT_WATER_ENABLED", "EVOL_THIRST_RATE",
        "EVOL_DRINK_RATE", "EVOL_DRINK_REACH", "EVOL_DRINK_THRESHOLD", "EVOL_CRITICAL_THIRST_THRESHOLD",
        "EVOL_DEHYDRATION_ENERGY_DRAIN", "EVOL_DEHYDRATION_DAMAGE_RATE", "EVOL_LETHAL_DRY_TIME",
        "EVOL_SOIL_WATER_REGEN", "EVOL_SOIL_WATER_EVAPORATION", "EVOL_PLANT_WATER_UPTAKE",
        "EVOL_PATCH_ECOLOGY", "EVOL_PATCH_ECOLOGY_EFFECTS", "EVOL_PATCH_ABLATION",
        "EVOL_PATCH_DEPLETION", "EVOL_PATCH_RECOVERY_LAG", "EVOL_PATCH_SUCCESSION_STAGE",
        "EVOL_PATCH_CORPSE_NUTRIENTS", "EVOL_PATCH_SENSORS", "EVOL_PATCH_FOOD_GRADIENT_SENSORS",
        "EVOL_FOOD_PAYOFF_SENSORS", "EVOL_PLANT_DEFENSE_COSTS",
        "EVOL_REPRODUCTION_DENSITY_GATE", "EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS",
        "EVOL_REPRODUCTION_MIN_RECENT_SUCCESSFUL_FEEDS",
        "EVOL_REPRODUCTION_SUCCESSFUL_FEED_WINDOW_TICKS",
        "EVOL_FREEZE_EVOLUTION", "EVOL_IMPORT_GENOME_COHORT",
        "EVOL_PREDATION_LOCOMOTION_PURSUIT_BLEND", "EVOL_PATCH_CELL_SIZE",
        "EVOL_PATCH_TELEMETRY_INTERVAL_TICKS", "EVOL_PATCH_TELEMETRY_TOP_N",
    };
    for (std::string_view name : kEnvNames) {
        if (const char* value = std::getenv(std::string(name).c_str()); value != nullptr && *value != '\0') {
            request.raw_overrides.push_back({std::string(name), value, "environment"});
        }
    }
    return request;
}

void apply_scenario_overrides(SimulationScenario& scenario,
                              const ScenarioOverrides& overrides,
                              std::vector<ScenarioOverrideRecord>& applied,
                              std::string_view source) {
    auto add = [&](std::string name, std::string value) {
        applied.push_back({std::move(name), std::move(value), std::string(source)});
    };
    if (overrides.basal_rate_scale) {
        scenario.basal_rate_scale = *overrides.basal_rate_scale;
        add("basal_rate_scale", std::to_string(*overrides.basal_rate_scale));
    }
    if (overrides.plant_growth_scale) {
        scenario.plant_growth_scale = *overrides.plant_growth_scale;
        add("plant_growth_scale", std::to_string(*overrides.plant_growth_scale));
    }
    if (overrides.max_age_seconds) {
        scenario.max_age_seconds = *overrides.max_age_seconds;
        add("max_age_seconds", std::to_string(*overrides.max_age_seconds));
    }
    if (overrides.starting_energy_fraction) {
        scenario.starting_energy_fraction = std::clamp(*overrides.starting_energy_fraction, 0.05, 1.0);
        add("starting_energy_fraction", std::to_string(*overrides.starting_energy_fraction));
    }
    if (overrides.terrain_size) {
        const auto size = std::max<std::size_t>(8, *overrides.terrain_size);
        scenario.environment.terrain.width_cells = static_cast<int>(size);
        scenario.environment.terrain.height_cells = static_cast<int>(size);
        add("terrain_size", std::to_string(size));
    }
    if (overrides.terrain_width) {
        const auto width = std::max<std::size_t>(8, *overrides.terrain_width);
        scenario.environment.terrain.width_cells = static_cast<int>(width);
        add("terrain_width", std::to_string(width));
    }
    if (overrides.terrain_height) {
        const auto height = std::max<std::size_t>(8, *overrides.terrain_height);
        scenario.environment.terrain.height_cells = static_cast<int>(height);
        add("terrain_height", std::to_string(height));
    }
    if (overrides.initial_population) {
        scenario.initial_population = *overrides.initial_population;
        add("initial_population", std::to_string(*overrides.initial_population));
    }
    if (overrides.initial_plants) {
        scenario.environment.plants.initial_count = *overrides.initial_plants;
        add("initial_plants", std::to_string(*overrides.initial_plants));
    }
    if (overrides.genome_seed) {
        scenario.genome_seed = *overrides.genome_seed;
        add("genome_seed", std::to_string(*overrides.genome_seed));
    }
    if (overrides.reproduction_seed) {
        scenario.reproduction_seed = *overrides.reproduction_seed;
        add("reproduction_seed", std::to_string(*overrides.reproduction_seed));
    }
}

ResolvedScenario resolve_scenario(const ScenarioRequest& request) {
    const ScenarioDefinition* definition = find_scenario_definition(request.scenario_name);
    ScenarioProvenance provenance{};
    provenance.requested_scenario_name = request.scenario_name;
    if (definition == nullptr) {
        warn(provenance.warnings, "SIM_PRESET", request.scenario_name, "unknown scenario; falling back to default");
        definition = find_scenario_definition("default");
    }

    SimulationScenario scenario = definition->factory();
    provenance.scenario_name = std::string(definition->name);
    provenance.category = definition->category;
    provenance.stability = definition->stability;
    provenance.description = std::string(definition->description);
    provenance.validator_label = std::string(definition->validator_label);
    provenance.warnings.insert(provenance.warnings.end(), request.warnings.begin(), request.warnings.end());

    apply_scenario_overrides(scenario, request.overrides, provenance.applied_overrides, "request");
    for (const ScenarioOverrideRecord& record : request.raw_overrides) {
        apply_raw_override(scenario, record, provenance.applied_overrides, provenance.warnings);
    }
    if (scenario.population.plant_high_pressure_capacity < scenario.population.plant_soft_capacity) {
        scenario.population.plant_high_pressure_capacity = scenario.population.plant_soft_capacity;
    }

    provenance.resolved_run_id = scenario.telemetry.run_id;
    provenance.json = scenario_provenance_json(scenario, provenance);
    scenario.telemetry.resolved_scenario_json = provenance.json;
    return ResolvedScenario{std::move(scenario), std::move(provenance)};
}

std::string scenario_provenance_json(const SimulationScenario& scenario,
                                     const ScenarioProvenance& provenance) {
    Json j;
    j["schema_version"] = 1;
    j["scenario_name"] = provenance.scenario_name;
    j["requested_scenario_name"] = provenance.requested_scenario_name;
    j["category"] = to_string(provenance.category);
    j["stability"] = to_string(provenance.stability);
    j["description"] = provenance.description;
    j["validator_label"] = provenance.validator_label;
    j["resolved_run_id"] = scenario.telemetry.run_id;
    j["applied_overrides"] = records_json(provenance.applied_overrides);
    j["ignored_or_invalid_overrides"] = warnings_json(provenance.warnings);
    j["runtime_config"] = {{"fixed_dt", scenario.telemetry.resolved_runtime_fixed_dt},
                           {"worker_count", scenario.telemetry.resolved_runtime_worker_count},
                           {"serial_jobs", scenario.telemetry.resolved_runtime_serial_jobs},
                           {"deterministic_parallel", scenario.telemetry.resolved_runtime_deterministic_parallel}};
    j["scenario"] = scenario_summary_json(scenario);
    return j.dump(2);
}

}  // namespace evolution::sim
