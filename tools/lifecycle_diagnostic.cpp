#include <spdlog/spdlog.h>
#include <iostream>
#include <iomanip>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

int main() {
    spdlog::set_level(spdlog::level::warn);

    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_benchmark_scenario();
    scenario.basal_rate_scale = 2.0;
    scenario.starting_energy_fraction = 1.0;
    scenario.max_age_seconds = 500.0;
    scenario.motor_blend = 1.0;
    scenario.brain_foraging = false;
    scenario.initial_population = 1;
    scenario.environment.plants.initial_count = 0;
    scenario.genome_seed = 1000;
    scenario.reproduction_seed = 1001;

    setup_scenario(app, storage, scenario);

    entt::entity tracked = entt::null;
    {
        auto& registry = app.registry();
        auto view = registry.view<LifecycleComponent, ReproductionComponent, MetabolismComponent>();
        for (auto entity : view) {
            tracked = entity;
            break;
        }
    }

    std::cerr << "Tracking fixed creature lifecycle state...\n";
    std::cerr << "TrackedEntity," << static_cast<std::uint32_t>(tracked) << "\n";
    std::cerr << "Tick,Exists,Age,StageIdx,ReproAllowed,Timer,Cooldown,Threshold,Energy,AdultCount,ReadyCount\n";

    for (int tick = 0; tick < 3000; ++tick) {
        app.tick();

        if (tick % 100 == 0 || tick == 999 || tick == 1499 || tick == 1999) {
            auto& registry = app.registry();
            auto view = registry.view<LifecycleComponent, ReproductionComponent, MetabolismComponent>();
            int adult_count = 0;
            int ready_count = 0;
            for (auto entity : view) {
                const auto& life = view.get<LifecycleComponent>(entity);
                const auto& repro = view.get<ReproductionComponent>(entity);
                const auto& metab = view.get<MetabolismComponent>(entity);
                if (life.reproduction_allowed) {
                    ++adult_count;
                }
                if (life.reproduction_allowed && repro.timer <= 0.0 &&
                    metab.energy >= repro.energy_threshold) {
                    ++ready_count;
                }
            }

            if (tracked != entt::null && registry.valid(tracked) &&
                registry.all_of<LifecycleComponent, ReproductionComponent, MetabolismComponent>(tracked)) {
                const auto& life = registry.get<LifecycleComponent>(tracked);
                const auto& repro = registry.get<ReproductionComponent>(tracked);
                const auto& metab = registry.get<MetabolismComponent>(tracked);
                std::cerr << tick << ",1,"
                          << std::fixed << std::setprecision(2) << life.age << ","
                          << life.stage_index << ","
                          << (life.reproduction_allowed ? 1 : 0) << ","
                          << repro.timer << ","
                          << repro.cooldown << ","
                          << repro.energy_threshold << ","
                          << metab.energy << ","
                          << adult_count << ","
                          << ready_count << "\n";
            } else {
                std::cerr << tick << ",0,-1,-1,-1,-1,-1,-1,-1,"
                          << adult_count << ","
                          << ready_count << "\n";
            }
        }
    }

    return 0;
}
