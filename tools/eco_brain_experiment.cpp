#include <spdlog/spdlog.h>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>
#include <iostream>
#include <iomanip>
#include <unordered_map>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/components.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

struct EntityState {
    double energy;
    double health;
    double speed;
    bool is_herb;
};

struct TickSample {
    int tick;
    int entities;
    int herbivores;
    int carnivores;
    double mean_energy;
    double mean_hunger;
    double mean_speed;
    double pct_moving;
    int energy_gainers;  // creatures whose energy went UP this tick
    int deaths;
    int births;
};

std::vector<TickSample> run_experiment(double motor_blend, bool brain_foraging,
                                       int ticks, int interval) {
    std::vector<TickSample> samples;
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 144;
    scenario.environment.terrain.height_cells = 144;
    scenario.environment.terrain.cell_size = 1.5f;
    scenario.environment.terrain.elevation_scale = 24.0f;
    scenario.environment.plants.initial_count = 120;  // EXTREMELY SCARCE
    scenario.initial_population = 180;
    scenario.population.hard_cap = 1800;
    scenario.population.target_cap = 1300;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;
    scenario.stats_interval_s = 99999.0;
    scenario.enable_species_info_logs = false;
    scenario.motor_blend = motor_blend;
    scenario.brain_foraging = brain_foraging;
    scenario.basal_rate_scale = 15.0;  // EXTREME metabolism
    scenario.plant_growth_scale = 0.05;  // VERY SLOW regrowth
    
    setup_scenario(app, storage, scenario);
    
    std::unordered_map<entt::entity, double> prev_energy;
    int prev_count = 180;
    
    for (int tick = 0; tick < ticks; ++tick) {
        // Snapshot before tick
        prev_energy.clear();
        auto pre_view = app.registry().view<MetabolismComponent>();
        for (auto e : pre_view) {
            prev_energy[e] = pre_view.get<MetabolismComponent>(e).energy;
        }
        
        app.tick();
        
        if (tick % interval == 0 || tick == ticks - 1) {
            auto& registry = app.registry();
            TickSample s{};
            s.tick = tick;
            double energy_sum = 0.0, hunger_sum = 0.0, speed_sum = 0.0;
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
                hunger_sum += (1.0 - ef);
                if (speed > 0.1) moving++;
                
                auto it = prev_energy.find(e);
                if (it != prev_energy.end() && meta.energy > it->second + 0.01) {
                    gainers++;  // Energy increased -> must have eaten
                }
                
                if (registry.all_of<HerbivoreTag>(e)) s.herbivores++;
                else if (registry.all_of<CarnivoreTag>(e)) s.carnivores++;
            }
            s.mean_energy = s.entities > 0 ? energy_sum / s.entities : 0.0;
            s.mean_hunger = s.entities > 0 ? hunger_sum / s.entities : 0.0;
            s.mean_speed = s.entities > 0 ? speed_sum / s.entities : 0.0;
            s.pct_moving = s.entities > 0 ? 100.0 * moving / s.entities : 0.0;
            s.energy_gainers = gainers;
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
    
    struct Condition { double motor_blend; bool brain_foraging; std::string name; };
    std::vector<Condition> conditions = {
        {0.0, true, "full_hardcoded"},
        {0.0, false, "brain_eat_only"},
        {1.0, true, "brain_move_hardcoded_eat"},
        {1.0, false, "full_brain"},
    };
    const int ticks = 1200;
    const int interval = 20;
    
    std::cerr << "=== ECOLOGICAL BRAIN EXPERIMENT ===\n";
    std::cerr << "120 plants, basal=15, growth=0.05, 1200 ticks\n\n";
    std::cout << "condition,tick,entities,herb,carn,mean_energy,mean_speed,pct_moving,energy_gainers,deaths,births\n";
    
    for (const auto& cond : conditions) {
        std::cerr << "Running " << cond.name << "...\n";
        auto samples = run_experiment(cond.motor_blend, cond.brain_foraging, ticks, interval);
        for (const auto& s : samples) {
            std::cout << cond.name << ","
                      << s.tick << "," << s.entities << ","
                      << s.herbivores << "," << s.carnivores << ","
                      << std::fixed << std::setprecision(4) << s.mean_energy << ","
                      << std::setprecision(3) << s.mean_speed << ","
                      << std::setprecision(1) << s.pct_moving << ","
                      << s.energy_gainers << ","
                      << s.deaths << ","
                      << s.births << "\n";
        }
    }
    return 0;
}
