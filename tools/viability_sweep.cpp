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

struct ViabilityResult {
    double basal_rate_scale;
    double starting_energy_fraction;
    double plant_growth_scale;
    int plant_count;
    int seed;
    int initial_population;

    int final_pop;
    double mean_pop;
    int births_total;
    int deaths_total;
    double mean_energy;
    double mean_plant_pop;
    int max_plant_pop;
    double survival_rate;
    int max_generation;
    int extinction_tick;  // -1 if never extinct
    int reproduction_ticks; // ticks with >0 births
    double score; // composite learnability score
    int ticks_completed;
    double wall_seconds;
    bool aborted_for_runtime;
    bool aborted_for_plants;
    bool aborted_for_population;
};

struct RunMetrics {
    double pop_sum = 0.0;
    double energy_sum = 0.0;
    double plant_pop_sum = 0.0;
    int pop_samples = 0;
    int births_total = 0;
    int deaths_total = 0;
    int max_plant_pop = 0;
    int max_generation = 0;
    int extinction_tick = -1;
    int reproduction_ticks = 0;
    int ticks_completed = 0;
    bool aborted_for_runtime = false;
    bool aborted_for_plants = false;
    bool aborted_for_population = false;
};

void configure_sweep_population_controls(SimulationScenario& scenario, int plant_count) {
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

ViabilityResult run_configuration(double basal_rate_scale,
                                   double starting_energy_fraction,
                                   double plant_growth_scale,
                                   int plant_count,
                                   int initial_population,
                                   int seed,
                                   int ticks,
                                   double max_runtime_s) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();

    // Apply sweep parameters
    scenario.basal_rate_scale = basal_rate_scale;
    scenario.starting_energy_fraction = starting_energy_fraction;
    scenario.plant_growth_scale = plant_growth_scale;
    scenario.environment.plants.initial_count = plant_count;
    scenario.initial_population = static_cast<std::size_t>(std::max(1, initial_population));
    scenario.genome_seed = static_cast<std::uint64_t>(seed);
    scenario.reproduction_seed = static_cast<std::uint64_t>(seed + 1);

    // Honest brains
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    configure_sweep_population_controls(scenario, plant_count);

    setup_scenario(app, storage, scenario);
    cap_vision_budget(app.registry());

    RunMetrics metrics;
    const int plant_abort_threshold =
        static_cast<int>(scenario.population.plant_high_pressure_capacity * 2);
    const int population_abort_threshold = std::max(initial_population * 3, 64);
    const auto wall_start = std::chrono::steady_clock::now();

    std::uint64_t last_births_total = 0;
    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();
        cap_vision_budget(app.registry());
        metrics.ticks_completed = tick + 1;

        auto& registry = app.registry();
        auto view = registry.view<MetabolismComponent, GenomeHandleComponent>();
        int pop = 0;
        double energy = 0.0;
        int gen_max = 0;
        int live_plants = 0;
        for (auto e : view) {
            ++pop;
            energy += view.get<MetabolismComponent>(e).energy;
            if (auto* fit = registry.try_get<FitnessComponent>(e)) {
                gen_max = std::max(gen_max, static_cast<int>(fit->offspring_count));
            }
        }
        auto plant_view = registry.view<PlantComponent>();
        for (auto e : plant_view) {
            if (plant_view.get<PlantComponent>(e).alive) {
                ++live_plants;
            }
        }

        metrics.pop_sum += pop;
        metrics.energy_sum += energy;
        metrics.plant_pop_sum += static_cast<double>(live_plants);
        ++metrics.pop_samples;
        metrics.max_generation = std::max(metrics.max_generation, gen_max);
        metrics.max_plant_pop = std::max(metrics.max_plant_pop, live_plants);

        if (auto* counters = app.world().population_event_counters()) {
            const auto births_total = counters->births_total;
            if (births_total > last_births_total) {
                ++metrics.reproduction_ticks;
                last_births_total = births_total;
            }
        }

        if (pop == 0 && metrics.extinction_tick < 0) {
            metrics.extinction_tick = tick;
        }
        if (pop > population_abort_threshold) {
            metrics.aborted_for_population = true;
            break;
        }
        if (live_plants > plant_abort_threshold) {
            metrics.aborted_for_plants = true;
            break;
        }
        if (max_runtime_s > 0.0 && ((tick + 1) % 64 == 0)) {
            const double elapsed_s =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count();
            if (elapsed_s > max_runtime_s) {
                metrics.aborted_for_runtime = true;
                break;
            }
        }
    }

    // Final census
    auto& registry = app.registry();
    auto view = registry.view<MetabolismComponent, GenomeHandleComponent>();
    int final_pop = 0;
    double final_energy = 0.0;
    int final_gen_max = 0;
    for (auto e : view) {
        ++final_pop;
        final_energy += view.get<MetabolismComponent>(e).energy;
        if (auto* fit = registry.try_get<FitnessComponent>(e)) {
            final_gen_max = std::max(final_gen_max, static_cast<int>(fit->offspring_count));
        }
    }

    // Count births/deaths from telemetry counters if available
    if (auto* counters = app.world().population_event_counters()) {
        metrics.births_total = static_cast<int>(counters->births_total);
        metrics.deaths_total = static_cast<int>(counters->deaths_total);
    }

    // Reproduction ticks: count generations as proxy for distinct reproduction events
    metrics.reproduction_ticks = final_gen_max;

    ViabilityResult result;
    result.basal_rate_scale = basal_rate_scale;
    result.starting_energy_fraction = starting_energy_fraction;
    result.plant_growth_scale = plant_growth_scale;
    result.plant_count = plant_count;
    result.initial_population = initial_population;
    result.seed = seed;
    result.final_pop = final_pop;
    result.mean_pop = metrics.pop_samples > 0 ? metrics.pop_sum / metrics.pop_samples : 0.0;
    result.births_total = metrics.births_total;
    result.deaths_total = metrics.deaths_total;
    result.mean_energy = metrics.pop_samples > 0 ? metrics.energy_sum / metrics.pop_samples : 0.0;
    result.mean_plant_pop =
        metrics.pop_samples > 0 ? metrics.plant_pop_sum / metrics.pop_samples : 0.0;
    result.max_plant_pop = metrics.max_plant_pop;
    result.survival_rate = result.mean_pop / static_cast<double>(std::max(1, initial_population));
    result.max_generation = metrics.max_generation;
    result.extinction_tick = metrics.extinction_tick;
    result.reproduction_ticks = metrics.reproduction_ticks;
    result.ticks_completed = metrics.ticks_completed;
    result.wall_seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count();
    result.aborted_for_runtime = metrics.aborted_for_runtime;
    result.aborted_for_plants = metrics.aborted_for_plants;
    result.aborted_for_population = metrics.aborted_for_population;

    // Composite learnability score:
    // - Dead zone: extinction -> 0
    // - Stagnant: no births -> 0
    // - Explosion: mean_pop > 400 -> penalized
    // - Learnable: sustained reproduction, moderate population
    if (result.aborted_for_runtime) {
        result.score = -1.0;
    } else if (result.aborted_for_population) {
        result.score = 0.0;
    } else if (result.aborted_for_plants) {
        result.score = 0.0;
    } else if (final_pop == 0) {
        result.score = 0.0;
    } else if (metrics.births_total == 0) {
        result.score = 0.1; // barely alive but not evolving
    } else {
        double turnover = std::min(1.0, metrics.births_total / 20.0); // normalize to ~20 births
        double pressure = std::max(0.0, 1.0 - result.mean_pop / 400.0); // penalize explosion
        double energy_health = std::min(1.0, result.mean_energy / 50.0);
        result.score = turnover * pressure * energy_health * 100.0;
    }

    return result;
}

std::string classify_regime(const ViabilityResult& r) {
    if (r.aborted_for_runtime) {
        return "TIMEOUT";
    }
    if (r.aborted_for_population) {
        return "EXPLOSION";
    }
    if (r.aborted_for_plants) {
        return "PLANT_ABORT";
    }
    if (r.final_pop == 0) {
        return "DEAD";
    }
    if (r.births_total == 0) {
        return "STAGNANT";
    }
    if (r.mean_pop > 400) {
        return "EXPLOSION";
    }
    if (r.score > 30.0) {
        return "LEARNABLE";
    }
    return "MARGINAL";
}

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::err);

    int ticks = 1500;
    int seeds_per_point = 1;
    int initial_population = 32;
    double fixed_basal = -1.0;
    double fixed_start = -1.0;
    int fixed_plants = -1;
    double max_runtime_s = 20.0;
    if (argc > 1) ticks = std::atoi(argv[1]);
    if (argc > 2) seeds_per_point = std::atoi(argv[2]);
    if (argc > 3) initial_population = std::atoi(argv[3]);
    if (argc > 4) fixed_basal = std::atof(argv[4]);
    if (argc > 5) fixed_start = std::atof(argv[5]);
    if (argc > 6) fixed_plants = std::atoi(argv[6]);
    if (argc > 7) max_runtime_s = std::atof(argv[7]);

    std::cerr << "=== VIABILITY FRONTIER SWEEP ===\n";
    std::cerr << "Ticks: " << ticks
              << ", Seeds per point: " << seeds_per_point
              << ", Initial population: " << initial_population
              << ", Max runtime/run: " << max_runtime_s << " s\n\n";

    // Parameter grids — focused on the critical basal_rate × starting_energy window
    // Validated sweet spot: basal≈1.5–2.0, start≈0.7–0.8 (see frontier_validator)
    const std::vector<double> basal_rates =
        (fixed_basal > 0.0) ? std::vector<double>{fixed_basal} : std::vector<double>{1.5, 2.0, 3.0};
    const std::vector<double> starting_fracs =
        (fixed_start > 0.0) ? std::vector<double>{fixed_start}
                            : std::vector<double>{0.5, 0.7, 0.8};
    const std::vector<double> plant_growths = {0.20};
    const std::vector<int> plant_counts =
        (fixed_plants > 0) ? std::vector<int>{fixed_plants}
                           : std::vector<int>{std::max(initial_population * 3, 64)};

    std::vector<ViabilityResult> all_results;

    int total_runs = static_cast<int>(basal_rates.size() * starting_fracs.size() *
                                       plant_growths.size() * plant_counts.size() * seeds_per_point);
    int run_idx = 0;

    for (double basal : basal_rates) {
        for (double start_frac : starting_fracs) {
            for (double plant_growth : plant_growths) {
                for (int plant_count : plant_counts) {
                    for (int s = 0; s < seeds_per_point; ++s) {
                        int seed = 1000 + s;
                        ++run_idx;
                        std::cerr << "Run " << run_idx << "/" << total_runs
                                  << " (basal=" << basal
                                  << " start=" << start_frac
                                  << " growth=" << plant_growth
                                  << " plants=" << plant_count
                                  << " seed=" << seed << ")\n";

                        auto result = run_configuration(basal, start_frac, plant_growth,
                                                        plant_count, initial_population, seed, ticks,
                                                        max_runtime_s);
                        const std::string regime = classify_regime(result);
                        std::cerr << "  -> " << regime
                                  << " ticks=" << result.ticks_completed
                                  << " births=" << result.births_total
                                  << " fin_pop=" << result.final_pop
                                  << " plants=" << std::fixed << std::setprecision(1)
                                  << result.mean_plant_pop
                                  << " wall=" << std::setprecision(2)
                                  << result.wall_seconds << "s\n";
                        all_results.push_back(result);
                    }
                }
            }
        }
    }

    // Aggregate by parameter combination
    struct Aggregate {
        double basal_rate_scale;
        double starting_energy_fraction;
        double plant_growth_scale;
        int plant_count;
        int n = 0;
        double mean_final_pop = 0.0;
        double mean_births = 0.0;
        double mean_deaths = 0.0;
        double mean_score = 0.0;
        double mean_plant_pop = 0.0;
        double max_plant_pop = 0.0;
        double survival_rate = 0.0; // fraction of seeds that didn't go extinct
        int dead_count = 0;
        int stagnant_count = 0;
        int explosion_count = 0;
        int learnable_count = 0;
        int marginal_count = 0;
        int timeout_count = 0;
        int plant_abort_count = 0;
    };

    std::vector<Aggregate> aggregates;
    for (double basal : basal_rates) {
        for (double start_frac : starting_fracs) {
            for (double plant_growth : plant_growths) {
                for (int plant_count : plant_counts) {
                    Aggregate agg;
                    agg.basal_rate_scale = basal;
                    agg.starting_energy_fraction = start_frac;
                    agg.plant_growth_scale = plant_growth;
                    agg.plant_count = plant_count;

                    for (const auto& r : all_results) {
                        if (r.basal_rate_scale == basal &&
                            r.starting_energy_fraction == start_frac &&
                            r.plant_growth_scale == plant_growth &&
                            r.plant_count == plant_count) {
                            ++agg.n;
                            agg.mean_final_pop += r.final_pop;
                            agg.mean_births += r.births_total;
                            agg.mean_deaths += r.deaths_total;
                            agg.mean_score += r.score;
                            agg.mean_plant_pop += r.mean_plant_pop;
                            agg.max_plant_pop = std::max(agg.max_plant_pop,
                                                         static_cast<double>(r.max_plant_pop));
                            if (r.final_pop > 0) ++agg.survival_rate;
                            std::string regime = classify_regime(r);
                            if (regime == "DEAD") ++agg.dead_count;
                            else if (regime == "STAGNANT") ++agg.stagnant_count;
                            else if (regime == "EXPLOSION") ++agg.explosion_count;
                            else if (regime == "LEARNABLE") ++agg.learnable_count;
                            else if (regime == "MARGINAL") ++agg.marginal_count;
                            else if (regime == "TIMEOUT") ++agg.timeout_count;
                            else if (regime == "PLANT_ABORT") ++agg.plant_abort_count;
                        }
                    }

                    if (agg.n > 0) {
                        agg.mean_final_pop /= agg.n;
                        agg.mean_births /= agg.n;
                        agg.mean_deaths /= agg.n;
                        agg.mean_score /= agg.n;
                        agg.mean_plant_pop /= agg.n;
                        agg.survival_rate /= agg.n;
                    }
                    aggregates.push_back(agg);
                }
            }
        }
    }

    // Sort by score descending
    std::sort(aggregates.begin(), aggregates.end(),
              [](const Aggregate& a, const Aggregate& b) {
                  return a.mean_score > b.mean_score;
              });

    // Print ranked table
    std::cerr << "\n=== RANKED PARAMETER COMBINATIONS ===\n";
    std::cerr << std::setw(6) << "Rank"
              << std::setw(8) << "Basal"
              << std::setw(8) << "Start"
              << std::setw(8) << "Growth"
              << std::setw(8) << "Plants"
              << std::setw(10) << "FinPop"
              << std::setw(10) << "Births"
              << std::setw(10) << "Deaths"
              << std::setw(10) << "Plants"
              << std::setw(10) << "MaxPlant"
              << std::setw(10) << "Score"
              << std::setw(10) << "Survive"
              << std::setw(10) << "Dead"
              << std::setw(10) << "Stagnant"
              << std::setw(10) << "Explode"
              << std::setw(10) << "Marginal"
              << std::setw(10) << "Learnable"
              << std::setw(10) << "Timeout"
              << std::setw(10) << "PlantAbt"
              << "\n";

    for (std::size_t i = 0; i < std::min(aggregates.size(), std::size_t(30)); ++i) {
        const auto& a = aggregates[i];
        std::cerr << std::setw(6) << (i + 1)
                  << std::setw(8) << std::fixed << std::setprecision(1) << a.basal_rate_scale
                  << std::setw(8) << std::setprecision(2) << a.starting_energy_fraction
                  << std::setw(8) << std::setprecision(2) << a.plant_growth_scale
                  << std::setw(8) << a.plant_count
                  << std::setw(10) << std::setprecision(1) << a.mean_final_pop
                  << std::setw(10) << std::setprecision(1) << a.mean_births
                  << std::setw(10) << std::setprecision(1) << a.mean_deaths
                  << std::setw(10) << std::setprecision(1) << a.mean_plant_pop
                  << std::setw(10) << std::setprecision(1) << a.max_plant_pop
                  << std::setw(10) << std::setprecision(1) << a.mean_score
                  << std::setw(10) << std::setprecision(2) << a.survival_rate
                  << std::setw(10) << a.dead_count
                  << std::setw(10) << a.stagnant_count
                  << std::setw(10) << a.explosion_count
                  << std::setw(10) << a.marginal_count
                  << std::setw(10) << a.learnable_count
                  << std::setw(10) << a.timeout_count
                  << std::setw(10) << a.plant_abort_count
                  << "\n";
    }

    // Write CSV
    std::ofstream csv("viability_sweep.csv");
    csv << "basal_rate_scale,starting_energy_fraction,plant_growth_scale,plant_count,"
        << "n,mean_final_pop,mean_births,mean_deaths,mean_plant_pop,max_plant_pop,mean_score,survival_rate,"
        << "dead_count,stagnant_count,explosion_count,marginal_count,learnable_count,timeout_count,plant_abort_count\n";
    for (const auto& a : aggregates) {
        csv << a.basal_rate_scale << ","
            << a.starting_energy_fraction << ","
            << a.plant_growth_scale << ","
            << a.plant_count << ","
            << a.n << ","
            << a.mean_final_pop << ","
            << a.mean_births << ","
            << a.mean_deaths << ","
            << a.mean_plant_pop << ","
            << a.max_plant_pop << ","
            << a.mean_score << ","
            << a.survival_rate << ","
            << a.dead_count << ","
            << a.stagnant_count << ","
            << a.explosion_count << ","
            << a.marginal_count << ","
            << a.learnable_count << ","
            << a.timeout_count << ","
            << a.plant_abort_count << "\n";
    }
    csv.close();
    std::cerr << "\nWrote viability_sweep.csv (" << aggregates.size() << " rows)\n";

    // Print frontier summary
    std::cerr << "\n=== FRONTIER SUMMARY ===\n";
    std::cerr << "TIMEOUT:   " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.timeout_count > 0; }) << " combinations\n";
    std::cerr << "PLANT_ABT: " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.plant_abort_count > 0; }) << " combinations\n";
    std::cerr << "EXPLOSION: " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.explosion_count > 0; }) << " combinations\n";
    std::cerr << "DEAD:      " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.dead_count == a.n; }) << " combinations\n";
    std::cerr << "STAGNANT:  " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.stagnant_count > 0 && a.dead_count < a.n; }) << " combinations\n";
    std::cerr << "MARGINAL:  " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.marginal_count > 0; }) << " combinations\n";
    std::cerr << "LEARNABLE: " << std::count_if(aggregates.begin(), aggregates.end(),
        [](const Aggregate& a) { return a.learnable_count > 0; }) << " combinations\n";

    return 0;
}
