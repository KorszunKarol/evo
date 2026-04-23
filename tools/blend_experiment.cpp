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
    double mean_hunger;
    double mean_speed;
    double brain_impulse_mean;
    double brain_impulse_std;
    double pct_moving;
    double pct_eat;
    double pct_attack;
    double pct_jump;
};

std::vector<TickSample> run_experiment(double blend, int ticks, int interval) {
    std::vector<TickSample> samples;
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;
    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 144;
    scenario.environment.terrain.height_cells = 144;
    scenario.environment.terrain.cell_size = 1.5f;
    scenario.environment.terrain.elevation_scale = 24.0f;
    scenario.environment.plants.initial_count = 1000;
    scenario.initial_population = 180;
    scenario.population.hard_cap = 1800;
    scenario.population.target_cap = 1300;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;
    scenario.stats_interval_s = 99999.0;
    scenario.enable_species_info_logs = false;
    scenario.motor_blend = blend;
    
    setup_scenario(app, storage, scenario);
    
    for (int tick = 0; tick < ticks; ++tick) {
        app.tick();
        if (tick % interval == 0 || tick == ticks - 1) {
            auto& registry = app.registry();
            TickSample s{};
            s.tick = tick;
            double energy_sum = 0.0, hunger_sum = 0.0, speed_sum = 0.0;
            double ix_sum = 0.0, iz_sum = 0.0, ix_sq = 0.0, iz_sq = 0.0;
            int moving = 0, eats = 0, attacks = 0, jumps = 0;
            
            auto view = registry.view<ActuationComponent, MetabolismComponent, KinematicsComponent>();
            for (auto e : view) {
                const auto& act = view.get<ActuationComponent>(e);
                const auto& meta = view.get<MetabolismComponent>(e);
                const auto& kin = view.get<KinematicsComponent>(e);
                s.entities++;
                double speed = std::sqrt(kin.linear_velocity.x*kin.linear_velocity.x +
                                         kin.linear_velocity.z*kin.linear_velocity.z);
                speed_sum += speed;
                double ef = meta.max_energy > 1e-6 ? meta.energy / meta.max_energy : 0.0;
                energy_sum += ef;
                hunger_sum += (1.0 - ef);
                ix_sum += act.impulse_x;
                iz_sum += act.impulse_z;
                ix_sq += act.impulse_x * act.impulse_x;
                iz_sq += act.impulse_z * act.impulse_z;
                if (speed > 0.1) moving++;
                if (act.eat) eats++;
                if (act.attack) attacks++;
                if (act.jump) jumps++;
                if (registry.all_of<HerbivoreTag>(e)) s.herbivores++;
                else if (registry.all_of<CarnivoreTag>(e)) s.carnivores++;
            }
            s.mean_energy = s.entities > 0 ? energy_sum / s.entities : 0.0;
            s.mean_hunger = s.entities > 0 ? hunger_sum / s.entities : 0.0;
            s.mean_speed = s.entities > 0 ? speed_sum / s.entities : 0.0;
            double mix = s.entities > 0 ? ix_sum / s.entities : 0.0;
            double miz = s.entities > 0 ? iz_sum / s.entities : 0.0;
            s.brain_impulse_mean = std::sqrt(mix*mix + miz*miz);
            double var = s.entities > 0 ? (ix_sq + iz_sq) / s.entities : 0.0;
            s.brain_impulse_std = std::sqrt(std::max(0.0, var));
            s.pct_moving = s.entities > 0 ? 100.0 * moving / s.entities : 0.0;
            s.pct_eat = s.entities > 0 ? 100.0 * eats / s.entities : 0.0;
            s.pct_attack = s.entities > 0 ? 100.0 * attacks / s.entities : 0.0;
            s.pct_jump = s.entities > 0 ? 100.0 * jumps / s.entities : 0.0;
            samples.push_back(s);
        }
    }
    return samples;
}

int main() {
    spdlog::set_level(spdlog::level::warn);
    const std::vector<double> blends = {0.0, 0.25, 0.5, 0.75, 1.0};
    const int ticks = 1200;
    const int interval = 20;
    
    std::cerr << "=== MOTOR BLEND EXPERIMENT ===\n";
    std::cerr << "Ticks=" << ticks << ", interval=" << interval << "\n";
    std::cout << "blend,tick,entities,herb,carn,mean_energy,mean_speed,brain_mean,brain_std,pct_moving,pct_eat,pct_attack,pct_jump\n";
    
    for (double blend : blends) {
        std::cerr << "Running blend=" << blend << "...\n";
        auto samples = run_experiment(blend, ticks, interval);
        for (const auto& s : samples) {
            std::cout << std::fixed << std::setprecision(2)
                      << blend << "," << s.tick << "," << s.entities << ","
                      << s.herbivores << "," << s.carnivores << ","
                      << std::setprecision(4) << s.mean_energy << ","
                      << std::setprecision(3) << s.mean_speed << ","
                      << std::setprecision(4) << s.brain_impulse_mean << ","
                      << std::setprecision(4) << s.brain_impulse_std << ","
                      << std::setprecision(1) << s.pct_moving << ","
                      << std::setprecision(1) << s.pct_eat << ","
                      << std::setprecision(1) << s.pct_attack << ","
                      << std::setprecision(1) << s.pct_jump << "\n";
        }
    }
    return 0;
}
