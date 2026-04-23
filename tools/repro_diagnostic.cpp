#include <spdlog/spdlog.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <iomanip>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

namespace {

void configure_diagnostic_population_controls(SimulationScenario& scenario) {
    const int plant_count = static_cast<int>(scenario.environment.plants.initial_count);
    const int soft_capacity = std::max(plant_count * 4, 256);
    const int high_pressure_capacity = std::max(plant_count * 8, soft_capacity + 128);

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

}  // namespace

int main(int argc, char** argv) {
    spdlog::set_level(spdlog::level::err);

    const int ticks = (argc > 1) ? std::atoi(argv[1]) : 3000;
    const int initial_population = (argc > 2) ? std::atoi(argv[2]) : 16;
    const int initial_plants = (argc > 3) ? std::atoi(argv[3]) : 64;
    const double basal_rate_scale = (argc > 4) ? std::atof(argv[4]) : 2.0;
    const double starting_energy_fraction = (argc > 5) ? std::atof(argv[5]) : 1.0;
    const double max_runtime_s = (argc > 6) ? std::atof(argv[6]) : 20.0;

    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = basal_rate_scale;
    scenario.starting_energy_fraction = starting_energy_fraction;
    scenario.plant_growth_scale = 0.20;
    scenario.environment.plants.initial_count = static_cast<std::size_t>(std::max(1, initial_plants));
    scenario.initial_population = static_cast<std::size_t>(std::max(1, initial_population));
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.max_age_seconds = 500.0; // longer life to allow reproduction
    scenario.genome_seed = 1000;
    scenario.reproduction_seed = 1001;
    configure_diagnostic_population_controls(scenario);

    setup_scenario(app, storage, scenario);
    cap_vision_budget(app.registry());

    std::cerr << "Diagnostic run: ticks=" << ticks
              << " pop=" << scenario.initial_population
              << " plants=" << scenario.environment.plants.initial_count
              << " basal=" << scenario.basal_rate_scale
              << " start=" << scenario.starting_energy_fraction
              << " age=500s"
              << " max_runtime=" << max_runtime_s << "s\n";
    std::cerr << "Tick,Population,Plants,MeanEnergy,ReadyParents,BirthsTotal,DeathsTotal,ReproTimer0,ReproEnergyOK,SampleTimers,Juveniles,Adults,AdultsEnergyOK,AdultsTimerOK,AdultsReady,AdultsReproduced\n";

    const auto wall_start = std::chrono::steady_clock::now();
    const int population_abort_threshold = std::max(initial_population * 3, 64);
    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();
        cap_vision_budget(app.registry());
        const int quick_population = static_cast<int>(
            app.registry().view<MetabolismComponent, GenomeHandleComponent>().size_hint());
        if (quick_population > population_abort_threshold) {
            std::cerr << "POPULATION_ABORT after tick " << tick
                      << " (population " << quick_population
                      << " > " << population_abort_threshold << ")\n";
            break;
        }

        const bool dense_late_sampling = (tick >= 1200 && tick % 50 == 0);
        if (tick % 200 == 0 || dense_late_sampling ||
            tick == 999 || tick == 1499 || tick == 1999 || tick == 2499) {
            auto& registry = app.registry();
            auto view = registry.view<MetabolismComponent, GenomeHandleComponent>();
            int pop = 0;
            int plants = 0;
            double energy = 0.0;
            int ready_parents = 0;
            int repro_timer_0 = 0;
            int repro_energy_ok = 0;

            auto repro_view = registry.view<ReproductionComponent, MetabolismComponent>();
            for (auto e : repro_view) {
                const auto& repro = repro_view.get<ReproductionComponent>(e);
                const auto& metab = repro_view.get<MetabolismComponent>(e);
                if (repro.timer <= 0.0) ++repro_timer_0;
                if (metab.energy >= repro.energy_threshold) ++repro_energy_ok;
                if (repro.timer <= 0.0 && metab.energy >= repro.energy_threshold) ++ready_parents;
            }

            for (auto e : view) {
                ++pop;
                energy += view.get<MetabolismComponent>(e).energy;
            }
            auto plant_view = registry.view<PlantComponent>();
            for (auto e : plant_view) {
                if (plant_view.get<PlantComponent>(e).alive) {
                    ++plants;
                }
            }

            int births = 0;
            int deaths = 0;
            if (auto* counters = app.world().population_event_counters()) {
                births = static_cast<int>(counters->births_total);
                deaths = static_cast<int>(counters->deaths_total);
            }

            // Sample first 3 creatures' timers
            double t0 = -1, t1 = -1, t2 = -1;
            int idx = 0;
            for (auto e : repro_view) {
                const auto& repro = repro_view.get<ReproductionComponent>(e);
                if (idx == 0) t0 = repro.timer;
                if (idx == 1) t1 = repro.timer;
                if (idx == 2) t2 = repro.timer;
                ++idx;
                if (idx >= 3) break;
            }

            // Reproduction funnel at this tick
            int juveniles = 0, adults = 0, adults_energy_ok = 0, adults_timer_ok = 0, adults_ready = 0, adults_reproduced = 0;
            auto funnel_view = registry.view<LifecycleComponent, ReproductionComponent, MetabolismComponent, FitnessComponent>();
            for (auto e : funnel_view) {
                const auto& life = funnel_view.get<LifecycleComponent>(e);
                const auto& repro = funnel_view.get<ReproductionComponent>(e);
                const auto& metab = funnel_view.get<MetabolismComponent>(e);
                const auto& fit = funnel_view.get<FitnessComponent>(e);
                if (!life.reproduction_allowed) {
                    ++juveniles;
                } else {
                    ++adults;
                    if (metab.energy >= repro.energy_threshold) ++adults_energy_ok;
                    if (repro.timer <= 0.0) ++adults_timer_ok;
                    if (metab.energy >= repro.energy_threshold && repro.timer <= 0.0) ++adults_ready;
                    if (fit.offspring_count > 0) ++adults_reproduced;
                }
            }

            std::cerr << tick << ","
                      << pop << ","
                      << plants << ","
                      << std::fixed << std::setprecision(1) << (pop > 0 ? energy / pop : 0.0) << ","
                      << ready_parents << ","
                      << births << ","
                      << deaths << ","
                      << repro_timer_0 << ","
                      << repro_energy_ok << ","
                      << std::setprecision(3) << t0 << "/" << t1 << "/" << t2 << ","
                      << juveniles << ","
                      << adults << ","
                      << adults_energy_ok << ","
                      << adults_timer_ok << ","
                      << adults_ready << ","
                      << adults_reproduced << "\n";
        }

        if (max_runtime_s > 0.0 && ((tick + 1) % 64 == 0)) {
            const double elapsed_s =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count();
            if (elapsed_s > max_runtime_s) {
                std::cerr << "TIMEOUT after tick " << tick
                          << " (" << std::fixed << std::setprecision(2)
                          << elapsed_s << "s wall time)\n";
                break;
            }
        }
    }

    return 0;
}
