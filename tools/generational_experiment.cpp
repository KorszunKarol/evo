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
    double avg_age;
    int gen0_count;  // original generation
    int gen1plus_count;  // offspring
};

std::vector<TickSample> run_generational(double motor_blend, bool brain_foraging,
                                          int ticks, int interval) {
    std::vector<TickSample> samples;
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 144;
    scenario.environment.terrain.height_cells = 144;
    scenario.environment.terrain.cell_size = 1.5f;
    scenario.environment.terrain.elevation_scale = 24.0f;
    scenario.environment.plants.initial_count = 250;
    scenario.initial_population = 120;  // START SMALLER for faster generations
    scenario.population.hard_cap = 800;
    scenario.population.target_cap = 500;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;
    scenario.stats_interval_s = 99999.0;
    scenario.enable_species_info_logs = false;
    scenario.enable_population_system = true;  // ENABLE rescue/culling
    scenario.motor_blend = motor_blend;
    scenario.brain_foraging = brain_foraging;
    scenario.basal_rate_scale = 10.0;
    scenario.plant_growth_scale = 0.12;
    scenario.max_age_seconds = 80.0;  // SHORTER lifespan for faster generations
    scenario.starting_energy_fraction = 0.5;
    // Reproduction parameters are entity-level (ReproductionComponent), not scenario-level
    
    setup_scenario(app, storage, scenario);
    
    // Track original genomes
    std::unordered_map<entt::entity, int> entity_generation;
    {
        auto view = app.registry().view<GenomeHandleComponent>();
        for (auto e : view) {
            entity_generation[e] = 0;
        }
    }
    
    std::unordered_map<entt::entity, double> prev_energy;
    int prev_count = 120;
    
    for (int tick = 0; tick < ticks; ++tick) {
        prev_energy.clear();
        auto pre_view = app.registry().view<MetabolismComponent>();
        for (auto e : pre_view) {
            prev_energy[e] = pre_view.get<MetabolismComponent>(e).energy;
        }
        
        app.tick();
        
        // Track new entities as generation N+1
        auto post_view = app.registry().view<GenomeHandleComponent>();
        for (auto e : post_view) {
            if (entity_generation.find(e) == entity_generation.end()) {
                // New entity - find max gen among parents or default to 1
                entity_generation[e] = 1;  // Simplified: all offspring are gen 1+
            }
        }
        
        if (tick % interval == 0 || tick == ticks - 1) {
            auto& registry = app.registry();
            TickSample s{};
            s.tick = tick;
            double energy_sum = 0.0, speed_sum = 0.0, age_sum = 0.0;
            int moving = 0, gainers = 0, gen0 = 0, gen1p = 0;
            
            auto view = registry.view<MetabolismComponent, KinematicsComponent, FitnessComponent>();
            for (auto e : view) {
                const auto& meta = view.get<MetabolismComponent>(e);
                const auto& kin = view.get<KinematicsComponent>(e);
                const auto& fit = view.get<FitnessComponent>(e);
                s.entities++;
                double speed = std::sqrt(kin.linear_velocity.x*kin.linear_velocity.x +
                                         kin.linear_velocity.z*kin.linear_velocity.z);
                speed_sum += speed;
                double ef = meta.max_energy > 1e-6 ? meta.energy / meta.max_energy : 0.0;
                energy_sum += ef;
                if (speed > 0.1) moving++;
                age_sum += fit.age_seconds;
                
                auto it = prev_energy.find(e);
                if (it != prev_energy.end() && meta.energy > it->second + 0.01) {
                    gainers++;
                }
                
                auto gen_it = entity_generation.find(e);
                if (gen_it != entity_generation.end() && gen_it->second == 0) {
                    gen0++;
                } else {
                    gen1p++;
                }
                
                if (registry.all_of<HerbivoreTag>(e)) s.herbivores++;
                else if (registry.all_of<CarnivoreTag>(e)) s.carnivores++;
            }
            s.mean_energy = s.entities > 0 ? energy_sum / s.entities : 0.0;
            s.mean_speed = s.entities > 0 ? speed_sum / s.entities : 0.0;
            s.pct_moving = s.entities > 0 ? 100.0 * moving / s.entities : 0.0;
            s.energy_gainers = gainers;
            s.deaths = std::max(0, prev_count - s.entities);
            s.births = std::max(0, s.entities - prev_count);
            s.avg_age = s.entities > 0 ? age_sum / s.entities : 0.0;
            s.gen0_count = gen0;
            s.gen1plus_count = gen1p;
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
        {1.0, false, "full_brain"},
    };
    const int ticks = 3600;  // 60 seconds sim time
    const int interval = 30;
    
    std::cerr << "=== GENERATIONAL EVOLUTION EXPERIMENT ===\n";
    std::cerr << "250 plants, basal=" << scenario.basal_rate_scale
              << ", start=" << scenario.starting_energy_fraction
              << ", growth=" << scenario.plant_growth_scale
              << ", max_age=" << scenario.max_age_seconds << "s, 3600 ticks\n";
    std::cerr << "Reproduction ENABLED. Tracking generational improvement.\n\n";
    std::cout << "condition,tick,entities,herb,carn,mean_energy,mean_speed,pct_moving,energy_gainers,deaths,births,avg_age,gen0,gen1plus\n";
    
    for (const auto& cond : conditions) {
        std::cerr << "Running " << cond.name << "...\n";
        auto samples = run_generational(cond.motor_blend, cond.brain_foraging, ticks, interval);
        for (const auto& s : samples) {
            std::cout << cond.name << ","
                      << s.tick << "," << s.entities << ","
                      << s.herbivores << "," << s.carnivores << ","
                      << std::fixed << std::setprecision(4) << s.mean_energy << ","
                      << std::setprecision(3) << s.mean_speed << ","
                      << std::setprecision(1) << s.pct_moving << ","
                      << s.energy_gainers << ","
                      << s.deaths << ","
                      << s.births << ","
                      << std::setprecision(1) << s.avg_age << ","
                      << s.gen0_count << ","
                      << s.gen1plus_count << "\n";
        }
    }
    return 0;
}
