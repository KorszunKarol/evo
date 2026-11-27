/**
 * @file main.cpp
 * @brief Headless entry point for resolved evolution scenarios.
 */

#include <spdlog/spdlog.h>

#include <algorithm>
#include <vector>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/carcass_system.h"
#include "evolution/sim/flora_v2_system.h"
#include "evolution/sim/flora_v3_system.h"
#include <atomic>
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/telemetry_system.h"

namespace {

void configure_log_level_from_env() {
    spdlog::set_level(spdlog::level::info);
    if (const char* v = std::getenv("EVOL_LOG_LEVEL"); v != nullptr && *v != '\0') {
        const std::string level(v);
        if (level == "trace") {
            spdlog::set_level(spdlog::level::trace);
        } else if (level == "debug") {
            spdlog::set_level(spdlog::level::debug);
        } else if (level == "info") {
            spdlog::set_level(spdlog::level::info);
        } else if (level == "warn" || level == "warning") {
            spdlog::set_level(spdlog::level::warn);
        } else if (level == "error") {
            spdlog::set_level(spdlog::level::err);
        } else if (level == "off") {
            spdlog::set_level(spdlog::level::off);
        } else {
            spdlog::warn("Invalid EVOL_LOG_LEVEL '{}'", level);
        }
    }
}

evolution::sim::SimulationConfig runtime_config_from_env() {
    evolution::sim::SimulationConfig sim_config{};
    if (const char* v = std::getenv("EVOL_WORKER_COUNT"); v != nullptr && *v != '\0') {
        try {
            sim_config.jobs.worker_count = static_cast<std::uint32_t>(std::stoul(v));
        } catch (...) {
            spdlog::warn("Invalid EVOL_WORKER_COUNT '{}'", v);
        }
    }
    if (const char* v = std::getenv("EVOL_JOBS_SERIAL"); v != nullptr && *v != '\0') {
        const std::string flag(v);
        sim_config.jobs.serial_mode = flag == "1" || flag == "true" || flag == "yes";
    }
    if (const char* v = std::getenv("EVOL_PERF_SUMMARY_INTERVAL_TICKS"); v != nullptr && *v != '\0') {
        try {
            sim_config.performance.summary_interval_ticks = std::max<std::uint64_t>(1, std::stoull(v));
        } catch (...) {
            spdlog::warn("Invalid EVOL_PERF_SUMMARY_INTERVAL_TICKS '{}'", v);
        }
    }
    return sim_config;
}

std::size_t steps_from_env() {
    std::size_t steps = 10800;
    if (const char* steps_env = std::getenv("SIM_STEPS"); steps_env != nullptr && *steps_env != '\0') {
        try {
            steps = static_cast<std::size_t>(std::stoull(steps_env));
        } catch (...) {
            spdlog::warn("Invalid SIM_STEPS value '{}', using default {}", steps_env, steps);
        }
    }
    return steps;
}

std::size_t max_exported_genomes_from_env() {
    if (const char* env = std::getenv("EVOL_EXPORT_ALIVE_GENOME_COHORT_MAX");
        env != nullptr && *env != '\0') {
        try {
            return static_cast<std::size_t>(std::stoull(env));
        } catch (...) {
            spdlog::warn("Invalid EVOL_EXPORT_ALIVE_GENOME_COHORT_MAX '{}'", env);
        }
    }
    return 0;
}

}  // namespace

namespace evolution::sim { extern std::atomic<long long> g_dbg[12]; }
int main() {
    using namespace evolution::sim;

    configure_log_level_from_env();
    spdlog::info("Launching evolution scenario");

    SimulationConfig sim_config = runtime_config_from_env();
    SimulationApp app(sim_config);
    evolution::genetics::GenomeStorage genome_storage;

    ScenarioRequest request = ScenarioRequest::from_environment();
    ResolvedScenario resolved = resolve_scenario(request);
    resolved.scenario.telemetry.resolved_runtime_fixed_dt = sim_config.fixed_dt;
    resolved.scenario.telemetry.resolved_runtime_worker_count = sim_config.jobs.worker_count;
    resolved.scenario.telemetry.resolved_runtime_serial_jobs = sim_config.jobs.serial_mode;
    resolved.provenance.json = scenario_provenance_json(resolved.scenario, resolved.provenance);
    resolved.scenario.telemetry.resolved_scenario_json = resolved.provenance.json;

    for (const ScenarioWarning& warning : resolved.provenance.warnings) {
        spdlog::warn("Scenario override warning for {}='{}': {}",
                     warning.name,
                     warning.value,
                     warning.message);
    }

    setup_scenario(app, genome_storage, resolved.scenario);

    const std::size_t steps = steps_from_env();
    spdlog::info("Using scenario '{}'", resolved.provenance.scenario_name);
    spdlog::info("Executing scenario for {} steps", steps);
    auto* telemetry = app.world().telemetry_system();
    for (std::size_t step = 0; step < steps; ++step) {
        const auto tick = app.tick_count();
        const auto start = std::chrono::steady_clock::now();
        app.tick();
        const double duration_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        if (telemetry != nullptr) {
            telemetry->record_completed_frame(tick, duration_ms);
        }
    }
    if (resolved.scenario.biomechanics_v2_enabled) {
        const auto* field = app.registry().ctx().get<CarcassField*>();
        const auto balance = field->balance(app.registry());
        spdlog::info("[biomechanics-v2] population={} residual_uJ={} residual_g={}",
                     app.registry().view<BiomechanicsV2>().size(), balance.energy_uJ, balance.grams);
    }
    if (const auto* flora = app.registry().ctx().find<FloraV2View>(); flora != nullptr) {
        const auto& grid = *flora->world;
        const auto metrics = grid.totals();
        const auto* counts = app.world().population_event_counters();
        std::size_t herbivores = 0, carnivores = 0, live_raised = 0;
        for (const auto [entity, diet] : app.registry().view<const DietComponent>().each()) {
            if (diet.type == DietType::Herbivore) ++herbivores;
            else ++carnivores;
        }
        for (const auto& plant : grid.seats) {
            if (plant.id != 0 && plant.live[flora_v2::low] == 0 && plant.live[flora_v2::high] > 0 &&
                plant.consumed_leaves > 0) ++live_raised;
        }
        spdlog::info("[v2-bridge] births={} herbivores={} carnivores={} bites={} browse_raises={} live_raised={} packets={} exported_lots={} flora_balanced={}",
                     counts != nullptr ? counts->births_total : 0, herbivores, carnivores, metrics.bites,
                     metrics.browse_raises, live_raised, metrics.packets,
                     grid.exported[flora_v2::kC] / 4, grid.balanced());
    }
    if (const auto* flora = app.registry().ctx().find<FloraV3View>(); flora != nullptr) {
        // Observer census with the reference form proxies (bench.cpp metrics); names never reach the sim.
        const auto& grid = *flora->world;
        const auto metrics = grid.totals();
        std::size_t herbivores = 0, carnivores = 0, live = 0, ripe = 0;
        std::size_t meadow = 0, fern = 0, shrub = 0, broadleaf = 0, conifer = 0, herbs = 0, tall = 0;
        double herb_area = 0.0, leaf_area = 0.0;
        std::vector<double> heights;
        for (const auto [entity, diet] : app.registry().view<const DietComponent>().each()) {
            if (diet.type == DietType::Herbivore) ++herbivores;
            else ++carnivores;
        }
        for (std::size_t seat = 0; seat < grid.plants.size(); ++seat) {
            const auto& p = grid.plants[seat];
            if (p.id == 0) continue;
            ++live;
            ripe += p.flesh > 0 ? 1 : 0;
            const auto& f = grid.shapes[seat];
            const int cell = static_cast<int>(seat) / flora_v3::kSlots;
            heights.push_back(f.height);
            const double area = static_cast<double>(flora_v3::leaf_lots(p)) / std::max(1, f.lma);
            leaf_area += area;
            herbs += p.wood == 0 ? 1 : 0;
            herb_area += p.wood == 0 ? area : 0.0;
            tall += f.height >= 5 ? 1 : 0;
            bool overhead = false;
            for (int j = grid.offsets[cell]; j < grid.offsets[cell + 1]; ++j) {
                const auto& other = grid.shapes[grid.edges[j].seat];
                overhead = overhead || (other.height >= 5 && other.area[5] + other.area[6] > 0);
            }
            const bool leaves = flora_v3::leaf_lots(p) > 0;
            if (p.wood == 0 && leaves && grid.irradiance[cell] >= 0.35F && !overhead) ++meadow;
            if (p.wood == 0 && leaves && overhead && p.g.dissection >= 128) ++fern;
            if (p.wood != 0 && f.height >= 0.65 && f.height < 5 && f.stems >= 2 && leaves) ++shrub;
            if (f.height >= 5 && f.stems == 1 && leaves) {
                broadleaf += f.lma >= 65 && f.lma < 160 ? 1 : 0;
                conifer += f.lma >= 160 ? 1 : 0;
            }
        }
        std::sort(heights.begin(), heights.end());
        std::size_t open = 0, land = 0;
        for (std::size_t i = 0; i < grid.cells.size(); ++i) {
            if (grid.cells[i].open_water) continue;
            ++land;
            open += grid.irradiance[i] >= 0.5F ? 1 : 0;
        }
        const auto residual = grid.residual();
        const auto* counts = app.world().population_event_counters();
        const auto percentile = [&](double q) {
            return heights.empty() ? 0.0 : heights[static_cast<std::size_t>(q * static_cast<double>(heights.size() - 1))];
        };
        spdlog::info("[flora-v3] live={} herbs={} herb_leaf_area_share={:.3f} open_ground_share={:.3f} meadow={} fern={} "
                     "shrub={} tall={} tall_broadleaf={} tall_conifer={} ripe_pct={:.2f} height_p50={:.2f} height_p95={:.2f} "
                     "height_max={:.2f} births={} fruits_built={} fallen={} fallen_swallowed={} swallowed={} carried_births={} "
                     "fruit_births={} drowned={} failed={} bites_g={} browse_raises={} creature_births={} herbivores={} "
                     "carnivores={} residual_CNWE={},{},{},{} balanced={}",
                     live, herbs, leaf_area > 0.0 ? herb_area / leaf_area : 0.0,
                     land != 0 ? static_cast<double>(open) / static_cast<double>(land) : 0.0, meadow, fern, shrub, tall,
                     broadleaf, conifer, live != 0 ? 100.0 * ripe / live : 0.0, percentile(0.5), percentile(0.95),
                     heights.empty() ? 0.0 : heights.back(), metrics.births, metrics.fruits, metrics.fallen,
                     metrics.fallen_swallowed, metrics.swallowed, metrics.carried_births, metrics.fruit_births,
                     metrics.drowned, metrics.failed, metrics.bites, metrics.browse_raises,
                     counts != nullptr ? counts->births_total : 0, herbivores, carnivores, residual[0], residual[1],
                     residual[2], residual[3], grid.balanced());
    }
    spdlog::info("[dbg] calls={} gut_full={} best={} best_fallen={} fruit_calls={} max_carry={} mean_rate_mg_s={} fallen_scanned={} fallen_in_reach={}", g_dbg[0].load(), g_dbg[1].load(), g_dbg[2].load(), g_dbg[3].load(), g_dbg[4].load(), g_dbg[5].load(), g_dbg[7] ? g_dbg[6] / g_dbg[7] : 0, g_dbg[8].load(), g_dbg[9].load());
    if (const char* checkpoint_path = std::getenv("EVOL_ENTITY_CHECKPOINT_PATH");
        checkpoint_path != nullptr && *checkpoint_path != '\0') {
        try {
            // Diagnostic only, after completed ticks and outside their timings.
            // This entity checkpoint is not yet a complete world-state digest.
            std::ofstream checkpoint;
            checkpoint.exceptions(std::ios::failbit | std::ios::badbit);
            checkpoint.open(checkpoint_path);
            checkpoint << "entity-checkpoint-v6\ncoverage ecs live_ai serialized_genomes environment_fields lineage world_control schedule brain_recurrence seeding_rng soil_timing population_cadence water_cache system_configuration\n";
            StateDigestBuilder clock;
            clock.fields(app.tick_count(), app.simulation_time(), app.fixed_dt());
            checkpoint << "clock " << clock.finish().hex() << '\n';
            for (const auto& section : digest_registry_state(app.registry())) {
                checkpoint << section.name << ' ' << section.digest.hex() << '\n';
            }
            for (const auto& section : digest_live_ai_state(app.registry(), app.ai_state())) {
                checkpoint << section.name << ' ' << section.digest.hex() << '\n';
            }
            for (const auto& section : digest_environment_state(app.world())) {
                checkpoint << section.name << ' ' << section.digest.hex() << '\n';
            }
            for (const auto& section : digest_world_control_state(app.world())) {
                checkpoint << section.name << ' ' << section.digest.hex() << '\n';
            }
            for (const auto& section : app.scheduler().state_digests()) {
                checkpoint << section.name << ' ' << section.digest.hex() << '\n';
            }
            StateDigestBuilder lineage;
            const auto* lineage_registry = app.world().lineage_registry();
            lineage.add(lineage_registry != nullptr);
            if (lineage_registry) lineage_registry->append_state_digest(lineage);
            checkpoint << "lineage " << lineage.finish().hex() << '\n';
            StateDigestBuilder genomes;
            const auto ids = genome_storage.ids();
            genomes.add(ids);
            for (const auto id : ids) genomes.add(genome_storage.serialized(id));
            checkpoint << "genomes " << genomes.finish().hex() << '\n';
            checkpoint.close();
        } catch (const std::exception& ex) {
            spdlog::error("Failed to export entity checkpoint '{}': {}", checkpoint_path, ex.what());
            return 2;
        }
    }
    if (const char* export_path = std::getenv("EVOL_EXPORT_ALIVE_GENOME_COHORT");
        export_path != nullptr && *export_path != '\0') {
        try {
            const std::size_t exported = export_alive_genome_cohort(
                app.registry(),
                genome_storage,
                std::filesystem::path(export_path),
                max_exported_genomes_from_env());
            spdlog::info("Exported {} alive genomes to {}", exported, export_path);
        } catch (const std::exception& ex) {
            spdlog::error("Failed to export alive genome cohort '{}': {}", export_path, ex.what());
            return 2;
        }
    }
    spdlog::info("Scenario complete at t={}s", app.simulation_time());
    return 0;
}
