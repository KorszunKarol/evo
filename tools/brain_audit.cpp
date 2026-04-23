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
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

struct BrainStats {
    int count = 0;
    int herbivores = 0;
    int carnivores = 0;
    double sum_impulse_x = 0.0;
    double sum_impulse_z = 0.0;
    double sum_impulse_sq = 0.0;
    int jumps = 0;
    int eats = 0;
    int attacks = 0;
    double sum_energy = 0.0;
    double sum_hunger = 0.0;
    double sum_speed = 0.0;
    int moving = 0; // |impulse| > 0.1

    // Herbivore-only
    double h_sum_impulse = 0.0;
    int h_eats = 0;
    int h_moving = 0;

    // Carnivore-only
    double c_sum_impulse = 0.0;
    int c_attacks = 0;
    int c_moving = 0;
};

BrainStats sample_brains(entt::registry& registry) {
    BrainStats s;
    auto view = registry.view<ActuationComponent, MetabolismComponent>();
    for (auto e : view) {
        const auto& act = view.get<ActuationComponent>(e);
        const auto& meta = view.get<MetabolismComponent>(e);
        s.count++;
        double ix = act.impulse_x;
        double iz = act.impulse_z;
        double imp = std::sqrt(ix*ix + iz*iz);
        s.sum_impulse_x += ix;
        s.sum_impulse_z += iz;
        s.sum_impulse_sq += imp * imp;
        if (act.jump) s.jumps++;
        if (act.eat) s.eats++;
        if (act.attack) s.attacks++;
        double energy_frac = meta.max_energy > 1e-6 ? meta.energy / meta.max_energy : 0.0;
        s.sum_energy += energy_frac;
        s.sum_hunger += (1.0 - energy_frac);
        if (imp > 0.1) s.moving++;

        if (registry.all_of<HerbivoreTag>(e)) {
            s.herbivores++;
            s.h_sum_impulse += imp;
            if (act.eat) s.h_eats++;
            if (imp > 0.1) s.h_moving++;
        } else if (registry.all_of<CarnivoreTag>(e)) {
            s.carnivores++;
            s.c_sum_impulse += imp;
            if (act.attack) s.c_attacks++;
            if (imp > 0.1) s.c_moving++;
        }
    }
    return s;
}

void print_header() {
    std::cout << "tick,entities,herb,carn,mean_impulse,std_impulse,%moving,%jump,%eat,%attack,mean_energy,mean_hunger,h_mean_impulse,h_%eat,h_%moving,c_mean_impulse,c_%attack,c_%moving\n";
}

void print_stats(int tick, const BrainStats& s) {
    if (s.count == 0) {
        std::cout << tick << ",0,,,,,,,,,,,,,,,,\n";
        return;
    }
    double mean_impulse = std::sqrt(s.sum_impulse_sq) / s.count;
    double variance = (s.sum_impulse_sq / s.count) - (mean_impulse * mean_impulse);
    double std_impulse = std::sqrt(std::max(0.0, variance));
    std::cout << tick << ","
              << s.count << ","
              << s.herbivores << ","
              << s.carnivores << ","
              << std::fixed << std::setprecision(4) << mean_impulse << ","
              << std_impulse << ","
              << std::setprecision(2) << (100.0 * s.moving / s.count) << ","
              << (100.0 * s.jumps / s.count) << ","
              << (100.0 * s.eats / s.count) << ","
              << (100.0 * s.attacks / s.count) << ","
              << std::setprecision(4) << (s.sum_energy / s.count) << ","
              << (s.sum_hunger / s.count) << ",";
    if (s.herbivores > 0) {
        std::cout << std::setprecision(4) << (s.h_sum_impulse / s.herbivores) << ","
                  << std::setprecision(2) << (100.0 * s.h_eats / s.herbivores) << ","
                  << (100.0 * s.h_moving / s.herbivores) << ",";
    } else {
        std::cout << ",,,";
    }
    if (s.carnivores > 0) {
        std::cout << std::setprecision(4) << (s.c_sum_impulse / s.carnivores) << ","
                  << std::setprecision(2) << (100.0 * s.c_attacks / s.carnivores) << ","
                  << (100.0 * s.c_moving / s.carnivores) << "\n";
    } else {
        std::cout << ",,\n";
    }
}

int main() {
    spdlog::set_level(spdlog::level::warn);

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
    scenario.stats_interval_s = 99999.0; // silence stats
    scenario.enable_species_info_logs = false;

    setup_scenario(app, storage, scenario);

    print_header();
    const int kTicks = 1200;
    const int kSampleInterval = 10;

    for (int tick = 0; tick < kTicks; ++tick) {
        app.tick();
        if (tick % kSampleInterval == 0) {
            auto stats = sample_brains(app.registry());
            print_stats(tick, stats);
        }
    }
    return 0;
}
