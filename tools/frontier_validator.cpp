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

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

struct FunnelSnapshot {
    int juveniles = 0;
    int adults = 0;
    int adults_energy_ok = 0;
    int adults_timer_ok = 0;
    int adults_ready = 0;
    int adults_reproduced = 0;
    double mean_adult_age = 0.0;
    double mean_adult_energy = 0.0;
};

struct RunResult {
    int final_pop = 0;
    int births_total = 0;
    int deaths_total = 0;
    int first_birth_tick = -1;
    int last_birth_tick = -1;
    int ticks_completed = 0;
    double wall_seconds = 0.0;
    std::string regime;
    FunnelSnapshot final_funnel;
};

struct PointConfig {
    double basal_rate_scale;
    double starting_energy_fraction;
};

struct PointStats {
    PointConfig config;
    int seeds = 0;
    double mean_final_pop = 0.0;
    double mean_births = 0.0;
    double mean_deaths = 0.0;
    double mean_ticks = 0.0;
    double mean_wall_s = 0.0;
    double std_final_pop = 0.0;
    double std_births = 0.0;
    int min_births = 0;
    int max_births = 0;
    double survival_rate = 0.0;
    double reproduction_rate = 0.0; // fraction of seeds with births > 0
    int dead_count = 0;
    int stagnant_count = 0;
    int marginal_count = 0;
    int learnable_count = 0;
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

FunnelSnapshot compute_funnel(entt::registry& registry) {
    FunnelSnapshot f;
    auto view = registry.view<LifecycleComponent, ReproductionComponent, MetabolismComponent, FitnessComponent>();
    double adult_age_sum = 0.0;
    double adult_energy_sum = 0.0;
    for (auto e : view) {
        const auto& life = view.get<LifecycleComponent>(e);
        const auto& repro = view.get<ReproductionComponent>(e);
        const auto& metab = view.get<MetabolismComponent>(e);
        const auto& fit = view.get<FitnessComponent>(e);
        if (!life.reproduction_allowed) {
            ++f.juveniles;
        } else {
            ++f.adults;
            adult_age_sum += life.age;
            adult_energy_sum += metab.energy;
            if (metab.energy >= repro.energy_threshold) ++f.adults_energy_ok;
            if (repro.timer <= 0.0) ++f.adults_timer_ok;
            if (metab.energy >= repro.energy_threshold && repro.timer <= 0.0) ++f.adults_ready;
            if (fit.offspring_count > 0) ++f.adults_reproduced;
        }
    }
    if (f.adults > 0) {
        f.mean_adult_age = adult_age_sum / f.adults;
        f.mean_adult_energy = adult_energy_sum / f.adults;
    }
    return f;
}

RunResult run_point(const PointConfig& cfg, int seed, int ticks, double max_runtime_s) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = cfg.basal_rate_scale;
    scenario.starting_energy_fraction = cfg.starting_energy_fraction;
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

    RunResult result;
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
                result.last_birth_tick = tick;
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
    result.final_funnel = compute_funnel(registry);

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

double compute_mean(const std::vector<int>& vals) {
    if (vals.empty()) return 0.0;
    return std::accumulate(vals.begin(), vals.end(), 0.0) / vals.size();
}

double compute_std(const std::vector<int>& vals, double mean) {
    if (vals.size() < 2) return 0.0;
    double sum_sq = 0.0;
    for (int v : vals) {
        double d = v - mean;
        sum_sq += d * d;
    }
    return std::sqrt(sum_sq / vals.size());
}

PointStats aggregate_point(const PointConfig& cfg, const std::vector<RunResult>& results) {
    PointStats stats;
    stats.config = cfg;
    stats.seeds = static_cast<int>(results.size());

    std::vector<int> final_pops;
    std::vector<int> births;
    std::vector<int> deaths;
    std::vector<int> tick_counts;
    std::vector<double> walls;

    for (const auto& r : results) {
        final_pops.push_back(r.final_pop);
        births.push_back(r.births_total);
        deaths.push_back(r.deaths_total);
        tick_counts.push_back(r.ticks_completed);
        walls.push_back(r.wall_seconds);
        if (r.final_pop > 0) ++stats.survival_rate;
        if (r.births_total > 0) ++stats.reproduction_rate;
        if (r.regime == "DEAD") ++stats.dead_count;
        else if (r.regime == "STAGNANT") ++stats.stagnant_count;
        else if (r.regime == "MARGINAL") ++stats.marginal_count;
        else if (r.regime == "LEARNABLE") ++stats.learnable_count;
    }

    stats.mean_final_pop = compute_mean(final_pops);
    stats.mean_births = compute_mean(births);
    stats.mean_deaths = compute_mean(deaths);
    stats.mean_ticks = compute_mean(tick_counts);
    stats.mean_wall_s = std::accumulate(walls.begin(), walls.end(), 0.0) / walls.size();
    stats.std_final_pop = compute_std(final_pops, stats.mean_final_pop);
    stats.std_births = compute_std(births, stats.mean_births);
    stats.min_births = *std::min_element(births.begin(), births.end());
    stats.max_births = *std::max_element(births.begin(), births.end());
    stats.survival_rate /= results.size();
    stats.reproduction_rate /= results.size();
    return stats;
}

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::err);

    int ticks = (argc > 1) ? std::atoi(argv[1]) : 3000;
    int seeds = (argc > 2) ? std::atoi(argv[2]) : 10;
    double max_runtime_s = (argc > 3) ? std::atof(argv[3]) : 30.0;

    const std::vector<PointConfig> pilot_points = {
        {2.0, 0.5},
        {2.0, 0.7},
        {3.0, 0.5},
        {3.0, 0.7},
    };

    std::cerr << "=== FRONTIER VALIDATOR ===\n";
    std::cerr << "Ticks: " << ticks << ", Seeds per point: " << seeds
              << ", Max runtime/run: " << max_runtime_s << "s\n\n";

    std::vector<PointStats> all_stats;

    for (const auto& cfg : pilot_points) {
        std::cerr << "Point: basal=" << cfg.basal_rate_scale
                  << " start=" << cfg.starting_energy_fraction << "\n";
        std::vector<RunResult> results;
        for (int s = 0; s < seeds; ++s) {
            int seed = 1000 + s;
            std::cerr << "  seed=" << seed << " ... " << std::flush;
            auto result = run_point(cfg, seed, ticks, max_runtime_s);
            results.push_back(result);
            std::cerr << result.regime
                      << " pop=" << result.final_pop
                      << " births=" << result.births_total
                      << " deaths=" << result.deaths_total
                      << " first=" << result.first_birth_tick
                      << " last=" << result.last_birth_tick
                      << " wall=" << std::fixed << std::setprecision(2) << result.wall_seconds << "s\n";
        }
        auto stats = aggregate_point(cfg, results);
        all_stats.push_back(stats);

        std::cerr << "  --- aggregate ---\n";
        int min_pop = results[0].final_pop;
        int max_pop = results[0].final_pop;
        for (const auto& r : results) {
            min_pop = std::min(min_pop, r.final_pop);
            max_pop = std::max(max_pop, r.final_pop);
        }
        std::cerr << "    final_pop: " << std::fixed << std::setprecision(1) << stats.mean_final_pop
                  << " +/- " << std::setprecision(1) << stats.std_final_pop
                  << " [" << min_pop << ", " << max_pop << "]\n";
    }

    // Summary table
    std::cerr << "\n=== SUMMARY TABLE ===\n";
    std::cerr << std::setw(8) << "Basal"
              << std::setw(8) << "Start"
              << std::setw(8) << "Seeds"
              << std::setw(10) << "FinPop"
              << std::setw(10) << "Births"
              << std::setw(10) << "Deaths"
              << std::setw(10) << "StdPop"
              << std::setw(10) << "StdBirth"
              << std::setw(10) << "MinBirth"
              << std::setw(10) << "MaxBirth"
              << std::setw(10) << "Survive"
              << std::setw(10) << "Repro"
              << std::setw(10) << "Dead"
              << std::setw(10) << "Stagnant"
              << std::setw(10) << "Marginal"
              << std::setw(10) << "Learnable"
              << "\n";
    for (const auto& s : all_stats) {
        std::cerr << std::setw(8) << std::fixed << std::setprecision(1) << s.config.basal_rate_scale
                  << std::setw(8) << std::setprecision(2) << s.config.starting_energy_fraction
                  << std::setw(8) << s.seeds
                  << std::setw(10) << std::setprecision(1) << s.mean_final_pop
                  << std::setw(10) << std::setprecision(1) << s.mean_births
                  << std::setw(10) << std::setprecision(1) << s.mean_deaths
                  << std::setw(10) << std::setprecision(1) << s.std_final_pop
                  << std::setw(10) << std::setprecision(1) << s.std_births
                  << std::setw(10) << s.min_births
                  << std::setw(10) << s.max_births
                  << std::setw(10) << std::setprecision(2) << s.survival_rate
                  << std::setw(10) << std::setprecision(2) << s.reproduction_rate
                  << std::setw(10) << s.dead_count
                  << std::setw(10) << s.stagnant_count
                  << std::setw(10) << s.marginal_count
                  << std::setw(10) << s.learnable_count
                  << "\n";
    }

    return 0;
}
