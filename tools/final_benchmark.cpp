#include <spdlog/spdlog.h>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>
#include <iostream>
#include <iomanip>
#include <numeric>
#include <random>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

struct SeedResult {
    int seed;
    int final_pop;
    int final_herb;
    int final_carn;
    double mean_pop;
    double mean_energy;
    int total_births;
    int total_deaths;
    double survival_rate; // fraction of initial 120 still alive
};

struct ExtendedResult {
    SeedResult base;
    double mean_fitness;
    double mean_memory_bearing;
    int feed_events;
    int generation_max;
};

ExtendedResult run_seed(int seed, bool honest_brains, int ticks) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.motor_blend = honest_brains ? 1.0 : 0.0;
    scenario.brain_foraging = honest_brains ? false : true;
    scenario.genome_seed = static_cast<std::uint64_t>(seed);
    scenario.reproduction_seed = static_cast<std::uint64_t>(seed + 1);

    setup_scenario(app, storage, scenario);

    double pop_sum = 0.0;
    double energy_sum = 0.0;
    double fitness_sum = 0.0;
    double memory_bearing_sum = 0.0;
    int memory_samples = 0;
    int sample_count = 0;
    int max_generation = 0;

    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();

        auto& registry = app.registry();
        int entities = 0;
        int herb = 0;
        int carn = 0;
        double tick_energy = 0.0;
        double tick_fitness = 0.0;

        auto view = registry.view<MetabolismComponent, KinematicsComponent>();
        for (auto e : view) {
            ++entities;
            const auto& meta = view.get<MetabolismComponent>(e);
            double ef = meta.max_energy > 1e-6 ? meta.energy / meta.max_energy : 0.0;
            tick_energy += ef;
            if (registry.all_of<HerbivoreTag>(e)) ++herb;
            else if (registry.all_of<CarnivoreTag>(e)) ++carn;

            if (const auto* fit = registry.try_get<FitnessComponent>(e)) {
                tick_fitness += fit->last_fitness;
            }
            if (const auto* mem = registry.try_get<MemoryComponent>(e)) {
                memory_bearing_sum += std::abs(mem->last_feed_bearing);
                ++memory_samples;
            }
            if (const auto* genome = registry.try_get<GenomeHandleComponent>(e)) {
                if (const auto* g = storage.get(genome->id)) {
                    max_generation = std::max(max_generation, static_cast<int>(g->generation()));
                }
            }
        }

        pop_sum += entities;
        energy_sum += tick_energy;
        fitness_sum += tick_fitness;
        ++sample_count;
    }

    auto& registry = app.registry();
    int final_pop = 0;
    int final_herb = 0;
    int final_carn = 0;
    auto final_view = registry.view<MetabolismComponent>();
    for (auto e : final_view) {
        ++final_pop;
        if (registry.all_of<HerbivoreTag>(e)) ++final_herb;
        else if (registry.all_of<CarnivoreTag>(e)) ++final_carn;
    }

    auto* counters = app.world().population_event_counters();
    std::uint64_t total_births = counters ? counters->births_total : 0;
    std::uint64_t total_deaths = counters ? counters->deaths_total : 0;

    ExtendedResult r{};
    r.base.seed = seed;
    r.base.final_pop = final_pop;
    r.base.final_herb = final_herb;
    r.base.final_carn = final_carn;
    r.base.mean_pop = sample_count > 0 ? pop_sum / sample_count : 0.0;
    r.base.mean_energy = sample_count > 0 ? energy_sum / sample_count : 0.0;
    r.base.total_births = static_cast<int>(total_births);
    r.base.total_deaths = static_cast<int>(total_deaths);
    r.base.survival_rate = final_pop / 120.0;
    r.mean_fitness = sample_count > 0 ? fitness_sum / sample_count : 0.0;
    r.mean_memory_bearing = memory_samples > 0 ? memory_bearing_sum / memory_samples : 0.0;
    r.generation_max = max_generation;
    return r;
}

static double mean(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    return std::accumulate(v.begin(), v.end(), 0.0) / v.size();
}

static double stddev(const std::vector<double>& v, double m) {
    if (v.size() < 2) return 0.0;
    double sq = 0.0;
    for (double x : v) {
        double d = x - m;
        sq += d * d;
    }
    return std::sqrt(sq / (v.size() - 1));
}

static void print_stats(const std::string& label, const std::vector<ExtendedResult>& results) {
    std::vector<double> final_pops, mean_pops, survival, births, deaths, mean_fitness, mean_mem_bear, gen_max;
    for (const auto& r : results) {
        final_pops.push_back(r.base.final_pop);
        mean_pops.push_back(r.base.mean_pop);
        survival.push_back(r.base.survival_rate);
        births.push_back(r.base.total_births);
        deaths.push_back(r.base.total_deaths);
        mean_fitness.push_back(r.mean_fitness);
        mean_mem_bear.push_back(r.mean_memory_bearing);
        gen_max.push_back(r.generation_max);
    }

    double fp_m = mean(final_pops);
    double fp_s = stddev(final_pops, fp_m);
    double mp_m = mean(mean_pops);
    double mp_s = stddev(mean_pops, mp_m);
    double sv_m = mean(survival);
    double sv_s = stddev(survival, sv_m);
    double br_m = mean(births);
    double br_s = stddev(births, br_m);
    double de_m = mean(deaths);
    double de_s = stddev(deaths, de_m);
    double fit_m = mean(mean_fitness);
    double fit_s = stddev(mean_fitness, fit_m);
    double mem_m = mean(mean_mem_bear);
    double mem_s = stddev(mean_mem_bear, mem_m);
    double gen_m = mean(gen_max);
    double gen_s = stddev(gen_max, gen_m);

    std::cerr << "\n=== " << label << " ===\n";
    std::cerr << "  final_pop:  " << std::fixed << std::setprecision(1) << fp_m
              << " +/- " << std::setprecision(1) << fp_s << "\n";
    std::cerr << "  mean_pop:   " << std::setprecision(1) << mp_m
              << " +/- " << std::setprecision(1) << mp_s << "\n";
    std::cerr << "  survival:   " << std::setprecision(3) << sv_m
              << " +/- " << std::setprecision(3) << sv_s << "\n";
    std::cerr << "  births:     " << std::setprecision(1) << br_m
              << " +/- " << std::setprecision(1) << br_s << "\n";
    std::cerr << "  deaths:     " << std::setprecision(1) << de_m
              << " +/- " << std::setprecision(1) << de_s << "\n";
    std::cerr << "  fitness:    " << std::setprecision(0) << fit_m
              << " +/- " << std::setprecision(0) << fit_s << "\n";
    std::cerr << "  mem_bearing:" << std::setprecision(3) << mem_m
              << " +/- " << std::setprecision(3) << mem_s << "\n";
    std::cerr << "  max_gen:    " << std::setprecision(1) << gen_m
              << " +/- " << std::setprecision(1) << gen_s << "\n";

    std::cout << label << ","
              << std::setprecision(1) << fp_m << "," << std::setprecision(1) << fp_s << ","
              << std::setprecision(1) << mp_m << "," << std::setprecision(1) << mp_s << ","
              << std::setprecision(3) << sv_m << "," << std::setprecision(3) << sv_s << ","
              << std::setprecision(1) << br_m << "," << std::setprecision(1) << br_s << ","
              << std::setprecision(1) << de_m << "," << std::setprecision(1) << de_s << ","
              << std::setprecision(0) << fit_m << "," << std::setprecision(0) << fit_s << ","
              << std::setprecision(3) << mem_m << "," << std::setprecision(3) << mem_s << ","
              << std::setprecision(1) << gen_m << "," << std::setprecision(1) << gen_s << "\n";
}

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::warn);

    int num_seeds = 5;
    int ticks = 20000;
    if (argc > 1) num_seeds = std::atoi(argv[1]);
    if (argc > 2) ticks = std::atoi(argv[2]);

    std::cerr << "=== HIGH-PRESSURE LONG BENCHMARK ===\n";
    std::cerr << "Seeds: " << num_seeds << ", Ticks: " << ticks << "\n";
    const SimulationScenario benchmark = make_benchmark_scenario();
    std::cerr << "Conditions: " << benchmark.environment.plants.initial_count
              << " plants, NO rescue, basal=" << benchmark.basal_rate_scale
              << ", start=" << benchmark.starting_energy_fraction
              << ", max_age=" << benchmark.max_age_seconds << "s\n";
    std::cerr << "Comparing hardcoded vs honest brains (fitness-aware crossover + memory)\n\n";

    std::cout << "condition,final_pop_mean,final_pop_sd,mean_pop_mean,mean_pop_sd,"
                 "survival_mean,survival_sd,births_mean,births_sd,deaths_mean,deaths_sd,"
                 "fitness_mean,fitness_sd,mem_bear_mean,mem_bear_sd,max_gen_mean,max_gen_sd\n";

    std::vector<ExtendedResult> hardcoded_results;
    std::vector<ExtendedResult> honest_results;

    for (int s = 0; s < num_seeds; ++s) {
        int seed = 1000 + s;
        std::cerr << "Seed " << seed << "...\n";
        hardcoded_results.push_back(run_seed(seed, false, ticks));
        honest_results.push_back(run_seed(seed, true, ticks));
    }

    print_stats("hardcoded", hardcoded_results);
    print_stats("honest", honest_results);

    // Paired comparison
    int wins = 0;
    for (std::size_t i = 0; i < hardcoded_results.size(); ++i) {
        if (honest_results[i].base.final_pop > hardcoded_results[i].base.final_pop) ++wins;
    }
    std::cerr << "\nPaired wins (honest > hardcoded): " << wins << "/" << num_seeds << "\n";

    return 0;
}
