// Reproducible plant-community diagnostic. Observation happens outside tick timing.
#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/energy.h"
#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim/population_monitor.h"

using namespace evolution::sim;
using Json = nlohmann::json;

int main(int argc, char** argv) {
    try {
        std::string output;
        std::uint32_t seed = 1337;
        std::size_t steps = 36000;
        bool baseline = false;
        bool dry = false;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--baseline") baseline = true;
            else if (arg == "--dry") dry = true;
            else if (i + 1 < argc && arg == "--seed") seed = std::stoul(argv[++i]);
            else if (i + 1 < argc && arg == "--steps") steps = std::stoull(argv[++i]);
            else if (i + 1 < argc && arg == "--output") output = argv[++i];
            else throw std::runtime_error("Usage: plant_community_probe --output FILE [--seed N] [--steps N] [--baseline] [--dry]");
        }
        if (output.empty()) throw std::runtime_error("--output is required");
        if (const auto parent = std::filesystem::path(output).parent_path(); !parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        spdlog::set_level(spdlog::level::err);
        // SIM_*/EVOL_* overrides apply, so a probe can replay an OEE run's seeds and switches.
        auto request = ScenarioRequest::from_environment();
        if (std::getenv("SIM_PRESET") == nullptr) request.scenario_name = "product_viewer";
        auto resolved = resolve_scenario(std::move(request));
        auto& scenario = resolved.scenario;
        scenario.environment.plants.seed = seed;
        scenario.telemetry.enabled = false;
        scenario.telemetry.profile = TelemetryProfile::Off;
        if (baseline) {
            scenario.primary_production.plant_development_enabled = false;
            scenario.patch_ecology.enable_canopy_competition = false;
            scenario.water_ecology.plant_water.lethal_stress_time_s = 0.0;
        }
        if (dry) {
            scenario.environment.water.water_level_percentile = 0.01;
            scenario.water_ecology.plant_water.rain_regen_rate = 0.0;
            scenario.water_ecology.plant_water.evaporation_rate = 0.03;
        }
        SimulationConfig runtime{};
        runtime.jobs.worker_count = 2;
        if (const char* workers = std::getenv("EVOL_WORKER_COUNT")) runtime.jobs.worker_count = std::stoul(workers);
        SimulationApp app(runtime);
        evolution::genetics::GenomeStorage genomes;
        setup_scenario(app, genomes, scenario);
        Json report{{"schema", "plant-community-v1"}, {"seed", seed}, {"baseline", baseline},
                    {"dry", dry}, {"fixed_dt", app.fixed_dt()},
                    {"scenario", Json::parse(scenario_provenance_json(scenario, resolved.provenance))},
                    {"samples", Json::array()}};
        std::set<EntityStableId> previous;
        std::uint64_t births = 0, deaths = 0, stress_deaths = 0;
        double max_energy_error = 0.0, max_nitrogen_error = 0.0;
        std::vector<double> timings;
        timings.reserve(steps);
        // Energy flows summed over each sample window (EU), for carrying-capacity models.
        double window_primary = 0.0, window_assimilated = 0.0, window_burn = 0.0, window_repro = 0.0;
        std::array<double, kEnergyFlowKindCount> window_effects{};
        auto observe = [&](bool sample, bool initial) {
            std::set<EntityStableId> current;
            std::array<std::size_t, 8> counts{};
            std::set<EcoPatchId> occupied;
            double energy = 0.0, nitrogen = 0.0, stress = 0.0, height = 0.0;
            std::size_t immature = 0, shoreline = 0;
            for (auto e : app.registry().view<PlantComponent, EntityStableIdComponent, TransformComponent>()) {
                const auto& p = app.registry().get<PlantComponent>(e);
                const auto id = app.registry().get<EntityStableIdComponent>(e).id;
                const auto position = app.registry().get<TransformComponent>(e).position;
                energy += p.energy + p.resprout_reserve_energy;
                nitrogen += p.nitrogen + p.resprout_reserve_nitrogen;
                if (!p.alive) continue;
                current.insert(id);
                if (!initial && !previous.contains(id)) ++births;
                ++counts[p.species_id];
                occupied.insert(p.patch_id);
                immature += p.development < 0.65;
                const auto dimensions = plant_dimensions(p, app.world().plant_species_registry()->get(p.species_id));
                height += dimensions.height;
                if (const auto* water = app.registry().try_get<PlantWaterComponent>(e)) stress += water->stress;
                shoreline += classify_water_zone(*app.world().water_map(), position.x, position.z) == WaterZone::Shoreline;
            }
            for (auto id : previous) if (!current.contains(id)) ++deaths;
            // Count terminal stress transitions once while the entity still exists.
            for (auto e : app.registry().view<PlantComponent, EntityStableIdComponent>()) {
                const auto& p = app.registry().get<PlantComponent>(e);
                if (!p.alive && p.death_cause == 2 && previous.contains(app.registry().get<EntityStableIdComponent>(e).id)) ++stress_deaths;
            }
            previous = std::move(current);
            if (!sample) return;
            double cover = 0.0;
            const auto* grid = app.world().eco_patch_grid();
            // Canopy cover c = 1 - exp(-sum LAI): every patch, patches holding plants, and the
            // patches animals stand in (what canopy stealth sees).
            std::vector<double> patch_cover, stand_cover, animal_cover;
            for (EcoPatchId id = 0; id < grid->patch_count(); ++id) {
                const double c = grid->canopy_cover(id);
                cover += c;
                patch_cover.push_back(c);
                if (occupied.contains(id)) stand_cover.push_back(c);
            }
            std::size_t genetic_herbivores = 0, genetic_carnivores = 0;
            for (auto e : app.registry().view<DietComponent, TransformComponent>()) {
                animal_cover.push_back(grid->canopy_cover(
                    grid->patch_at(app.registry().get<TransformComponent>(e).position)));
                const bool carnivore = app.registry().get<DietComponent>(e).type == DietType::Carnivore;
                ++(carnivore ? genetic_carnivores : genetic_herbivores);
            }
            const auto quantiles = [](std::vector<double> v) {
                if (v.empty()) return Json::object();
                std::sort(v.begin(), v.end());
                const auto q = [&](double p) { return v[static_cast<std::size_t>((v.size() - 1) * p)]; };
                return Json{{"n", v.size()}, {"min", v.front()}, {"p50", q(0.5)}, {"p90", q(0.9)},
                            {"p99", q(0.99)}, {"max", v.back()},
                            {"frac_above_0_95", static_cast<double>(std::count_if(v.begin(), v.end(),
                                [](double c) { return c > 0.95; })) / static_cast<double>(v.size())}};
            };
            const double n = static_cast<double>(previous.size());
            const auto stocks = capture_nitrogen_stocks(app.registry(), app.world().soil_volume());
            report["samples"].push_back({{"tick", app.tick_count()}, {"sim_time", app.simulation_time()},
                {"plants", previous.size()}, {"species_counts", counts}, {"births", births}, {"deaths", deaths},
                {"stress_deaths", stress_deaths}, {"immature", immature}, {"shoreline", shoreline},
                {"occupied_cells", occupied.size()}, {"grid_cells", grid->patch_count()},
                {"mean_cover", cover / grid->patch_count()}, {"cover_patches", quantiles(patch_cover)},
                {"cover_stands", quantiles(stand_cover)}, {"cover_animals", quantiles(animal_cover)},
                {"genetic_herbivores", genetic_herbivores}, {"genetic_carnivores", genetic_carnivores},
                {"mean_height", n > 0 ? height / n : 0.0},
                {"mean_stress", n > 0 ? stress / n : 0.0}, {"plant_energy", energy}, {"plant_nitrogen", nitrogen},
                {"soil_nitrogen", stocks.soil_mineral}, {"creatures", capture_legacy_energy_stocks(app.registry()).creature_count}});
            const auto* frame = app.world().energy_economy().frame();
            Json flows{{"primary_production", window_primary}, {"assimilated", window_assimilated},
                       {"metabolic_movement", window_burn}, {"reproductive_investment", window_repro}};
            for (std::size_t k = 0; k < kEnergyFlowKindCount; ++k) flows["effect_" + std::to_string(k)] = window_effects[k];
            report["samples"].back()["flows_window_eu"] = flows;
            if (frame != nullptr) {
                report["samples"].back()["stocks_eu"] = {{"creature_metabolic", frame->closing.creature_metabolic},
                    {"creature_gut", frame->closing.creature_gut_substrate}, {"plant", frame->closing.plant_stored},
                    {"carcass", frame->closing.carcass_stored}, {"tissue", frame->closing.tissue_stored}};
            }
            window_primary = window_assimilated = window_burn = window_repro = 0.0;
            window_effects.fill(0.0);
        };
        observe(true, true);
        for (std::size_t i = 0; i < steps; ++i) {
            const auto start = std::chrono::steady_clock::now();
            app.tick();
            timings.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
            if (const auto* ledger = app.world().energy_economy().frame()) {
                max_energy_error = std::max(max_energy_error, std::abs(ledger->closure_error));
                max_nitrogen_error = std::max(max_nitrogen_error, std::abs(ledger->nitrogen_closure_error));
                window_primary += ledger->primary_production;
                window_assimilated += ledger->assimilated_energy;
                window_burn += ledger->metabolic_movement_expenditure;
                window_repro += ledger->reproductive_investment;
                for (std::size_t k = 0; k < kEnergyFlowKindCount; ++k) window_effects[k] += ledger->tracked_storage_effects[k];
            }
            observe((i + 1) % 1800 == 0 || i + 1 == steps, false);
        }
        std::sort(timings.begin(), timings.end());
        auto percentile = [&](double p) { return timings.empty() ? 0.0 : timings[static_cast<std::size_t>((timings.size() - 1) * p)]; };
        report["tick_ms"] = {{"p50", percentile(.5)}, {"p95", percentile(.95)}, {"p99", percentile(.99)}};
        report["max_energy_closure_error"] = max_energy_error;
        report["max_nitrogen_closure_error"] = max_nitrogen_error;
        report["final_ecs_digest"] = Json::object();
        for (const auto& section : digest_registry_state(app.registry())) report["final_ecs_digest"][section.name] = section.digest.hex();
        std::ofstream file(output);
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file << report.dump(2) << '\n';
        std::cout << output << " plants=" << previous.size() << " births=" << births << " deaths=" << deaths << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
