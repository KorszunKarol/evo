#include <spdlog/spdlog.h>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>
#include <iostream>
#include <iomanip>
#include <numeric>
#include <algorithm>
#include <fstream>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

struct SearchResult {
    double basal_rate_scale;
    double starting_energy_fraction;
    int final_pop;
    int births_total;
    int deaths_total;
    int first_birth_tick;
    int ticks_completed;
    double wall_seconds;
    std::string regime;
};

void configure_population_controls(SimulationScenario& scenario, int plant_count) {
    const int soft_capacity = std::max(plant_count * 4, 600);
    const int high_pressure_capacity = std::max(plant_count * 8, soft_capacity + 200);
    scenario.population.plant_soft_capacity = static_cast<std::size_t>(soft_capacity);
    scenario.population.plant_high_pressure_capacity = static_cast<std::size_t>(high_pressure_capacity);
    scenario.population.min_plant_seeding_multiplier = 0.01;
    scenario.population.max_plant_seeding_multiplier = 1.0;
    scenario.population.plant_pressure_gain = 1.5;
    scenario.population.density_feedback_gain = 1.0;
    scenario.population.herbivore_pressure_gain = 0.8;
    scenario.population.seeding_update_interval_s = 0.5;
}

void cap_vision_budget(entt::registry& registry) {
    auto view = registry.view<VisionComponent>();
    for (auto entity : view) {
        auto& vision = view.get<VisionComponent>(entity);
        vision.num_rays = std::min<std::uint32_t>(vision.num_rays, 8);
        vision.max_range = std::min(vision.max_range, 12.0);
    }
}

SearchResult run_point(double basal, double start, int seed, int ticks, double max_runtime_s) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = basal;
    scenario.starting_energy_fraction = start;
    scenario.plant_growth_scale = 0.20;
    scenario.environment.plants.initial_count = 96;
    scenario.initial_population = 32;
    scenario.genome_seed = static_cast<std::uint64_t>(seed);
    scenario.reproduction_seed = static_cast<std::uint64_t>(seed + 1);
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.max_age_seconds = 500.0;
    configure_population_controls(scenario, 96);
    setup_scenario(app, storage, scenario);
    cap_vision_budget(app.registry());

    SearchResult result;
    result.basal_rate_scale = basal;
    result.starting_energy_fraction = start;
    const auto wall_start = std::chrono::steady_clock::now();
    std::uint64_t last_births_total = 0;

    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();
        cap_vision_budget(app.registry());
        result.ticks_completed = tick + 1;

        auto& registry = app.registry();
        int pop = static_cast<int>(registry.view<MetabolismComponent, GenomeHandleComponent>().size_hint());

        if (auto* counters = app.world().population_event_counters()) {
            const auto births_total = counters->births_total;
            if (births_total > last_births_total) {
                if (result.first_birth_tick < 0) result.first_birth_tick = tick;
                last_births_total = births_total;
            }
        }

        if (pop == 0) {
            result.regime = "DEAD";
            break;
        }

        if (max_runtime_s > 0.0 && ((tick + 1) % 64 == 0)) {
            const double elapsed = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - wall_start).count();
            if (elapsed > max_runtime_s) {
                result.regime = "TIMEOUT";
                break;
            }
        }
    }

    auto& registry = app.registry();
    result.final_pop = static_cast<int>(registry.view<MetabolismComponent, GenomeHandleComponent>().size_hint());

    if (auto* counters = app.world().population_event_counters()) {
        result.births_total = static_cast<int>(counters->births_total);
        result.deaths_total = static_cast<int>(counters->deaths_total);
    }

    if (result.regime.empty()) {
        if (result.births_total == 0) result.regime = "STAGNANT";
        else if (result.births_total >= 5 && result.final_pop >= 10) result.regime = "LEARNABLE";
        else result.regime = "MARGINAL";
    }

    result.wall_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - wall_start).count();
    return result;
}

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::err);

    int ticks = (argc > 1) ? std::atoi(argv[1]) : 2000;
    int seed = (argc > 2) ? std::atoi(argv[2]) : 1000;
    double max_runtime_s = (argc > 3) ? std::atof(argv[3]) : 20.0;

    std::cerr << "=== DENSE LOCAL SEARCH ===\n";
    std::cerr << "Centered on basal~2.0, start~0.7 | Ticks=" << ticks
              << " Seed=" << seed << " MaxRuntime=" << max_runtime_s << "s\n\n";

    const std::vector<double> basal_rates = {1.5, 1.75, 2.0, 2.25, 2.5};
    const std::vector<double> starting_fracs = {0.4, 0.5, 0.6, 0.7, 0.8};

    std::vector<SearchResult> results;
    int total = static_cast<int>(basal_rates.size() * starting_fracs.size());
    int idx = 0;

    for (double basal : basal_rates) {
        for (double start : starting_fracs) {
            ++idx;
            std::cerr << "[" << idx << "/" << total << "] basal=" << basal
                      << " start=" << start << " ... " << std::flush;
            auto r = run_point(basal, start, seed, ticks, max_runtime_s);
            results.push_back(r);
            std::cerr << r.regime << " pop=" << r.final_pop
                      << " births=" << r.births_total
                      << " wall=" << std::fixed << std::setprecision(2) << r.wall_seconds << "s\n";
        }
    }

    // Sort by births desc, then final_pop desc
    std::sort(results.begin(), results.end(), [](const SearchResult& a, const SearchResult& b) {
        if (a.births_total != b.births_total) return a.births_total > b.births_total;
        return a.final_pop > b.final_pop;
    });

    std::cerr << "\n=== RANKED RESULTS ===\n";
    std::cerr << std::setw(6) << "Rank"
              << std::setw(8) << "Basal"
              << std::setw(8) << "Start"
              << std::setw(10) << "FinPop"
              << std::setw(10) << "Births"
              << std::setw(10) << "Deaths"
              << std::setw(12) << "FirstBirth"
              << std::setw(10) << "Regime"
              << std::setw(10) << "Wall(s)"
              << "\n";
    for (std::size_t i = 0; i < results.size(); ++i) {
        const auto& r = results[i];
        std::cerr << std::setw(6) << (i + 1)
                  << std::setw(8) << std::fixed << std::setprecision(2) << r.basal_rate_scale
                  << std::setw(8) << std::setprecision(2) << r.starting_energy_fraction
                  << std::setw(10) << r.final_pop
                  << std::setw(10) << r.births_total
                  << std::setw(10) << r.deaths_total
                  << std::setw(12) << r.first_birth_tick
                  << std::setw(10) << r.regime
                  << std::setw(10) << std::setprecision(2) << r.wall_seconds
                  << "\n";
    }

    // Write CSV
    std::ofstream csv("dense_search.csv");
    csv << "rank,basal_rate_scale,starting_energy_fraction,final_pop,births_total,deaths_total,first_birth_tick,regime,wall_seconds\n";
    for (std::size_t i = 0; i < results.size(); ++i) {
        const auto& r = results[i];
        csv << (i + 1) << ","
            << r.basal_rate_scale << ","
            << r.starting_energy_fraction << ","
            << r.final_pop << ","
            << r.births_total << ","
            << r.deaths_total << ","
            << r.first_birth_tick << ","
            << r.regime << ","
            << r.wall_seconds << "\n";
    }
    csv.close();
    std::cerr << "\nWrote dense_search.csv (" << results.size() << " rows)\n";

    return 0;
}
