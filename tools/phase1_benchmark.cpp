#include <spdlog/spdlog.h>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>
#include <iostream>
#include <iomanip>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

struct TickSample {
    int tick;
    int entities;
    int herbivores;
    int carnivores;
    double mean_energy;
    double mean_speed;
    double pct_moving;
    int energy_gainers;
    int deaths;
    int births;
};

std::vector<TickSample> run_experiment(bool honest_brains, int ticks, int interval) {
    std::vector<TickSample> samples;
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario = make_profile_scenario();
    // HONEST CONFIG: brain fully controls movement and eating
    scenario.motor_blend = honest_brains ? 1.0 : 0.0;
    scenario.brain_foraging = honest_brains ? false : true;

    setup_scenario(app, storage, scenario);
    
    int prev_count = 120;
    
    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();
        
        if (tick % interval == 0 || tick == ticks - 1) {
            auto& registry = app.registry();
            TickSample s{};
            s.tick = tick;
            double energy_sum = 0.0, speed_sum = 0.0;
            int moving = 0, gainers = 0;
            
            auto view = registry.view<MetabolismComponent, KinematicsComponent>();
            for (auto e : view) {
                const auto& meta = view.get<MetabolismComponent>(e);
                const auto& kin = view.get<KinematicsComponent>(e);
                s.entities++;
                double speed = std::sqrt(kin.linear_velocity.x*kin.linear_velocity.x +
                                         kin.linear_velocity.z*kin.linear_velocity.z);
                speed_sum += speed;
                double ef = meta.max_energy > 1e-6 ? meta.energy / meta.max_energy : 0.0;
                energy_sum += ef;
                if (speed > 0.1) moving++;
                
                if (registry.all_of<HerbivoreTag>(e)) s.herbivores++;
                else if (registry.all_of<CarnivoreTag>(e)) s.carnivores++;
            }
            s.mean_energy = s.entities > 0 ? energy_sum / s.entities : 0.0;
            s.mean_speed = s.entities > 0 ? speed_sum / s.entities : 0.0;
            s.pct_moving = s.entities > 0 ? 100.0 * moving / s.entities : 0.0;
            s.deaths = std::max(0, prev_count - s.entities);
            s.births = std::max(0, s.entities - prev_count);
            prev_count = s.entities;
            samples.push_back(s);
        }
    }
    return samples;
}

int main() {
    spdlog::set_level(spdlog::level::warn);
    
    struct Condition { bool honest; std::string name; };
    std::vector<Condition> conditions = {
        {false, "hardcoded"},
        {true, "honest_brains"},
    };
    const int ticks = 3600;
    const int interval = 30;
    
    std::cerr << "=== PHASE 1 BENCHMARK ===\n";
    std::cerr << "Comparing hardcoded vs honest brains (input fix + no steering override)\n";
    const SimulationScenario profile = make_profile_scenario();
    std::cerr << profile.environment.plants.initial_count
              << " plants, basal=" << profile.basal_rate_scale
              << ", start=" << profile.starting_energy_fraction
              << ", growth=" << profile.plant_growth_scale
              << ", max_age=" << profile.max_age_seconds << "s, "
              << ticks << " ticks\n\n";
    std::cout << "condition,tick,entities,herb,carn,mean_energy,mean_speed,pct_moving,deaths,births\n";
    
    for (const auto& cond : conditions) {
        std::cerr << "Running " << cond.name << "...\n";
        auto samples = run_experiment(cond.honest, ticks, interval);
        for (const auto& s : samples) {
            std::cout << cond.name << ","
                      << s.tick << "," << s.entities << ","
                      << s.herbivores << "," << s.carnivores << ","
                      << std::fixed << std::setprecision(4) << s.mean_energy << ","
                      << std::setprecision(3) << s.mean_speed << ","
                      << std::setprecision(1) << s.pct_moving << ","
                      << s.deaths << "," << s.births << "\n";
        }
    }
    return 0;
}
