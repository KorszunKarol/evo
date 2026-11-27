#include "evolution/sim/population_monitor.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <cmath>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

StateDigestCoverage PopulationSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [config, tick] = *this;
    digest.fields(config, tick);
    return StateDigestCoverage::Covered;
}

namespace {

[[nodiscard]] double safe_ratio(double numerator, double denominator) noexcept {
    if (std::abs(denominator) < 1e-9) {
        return 0.0;
    }
    return numerator / denominator;
}

[[nodiscard]] double derive_world_area(const Terrain* terrain, const PopulationConfig& config) {
    if (config.world_area_override > 0.0) {
        return config.world_area_override;
    }
    if (terrain != nullptr) {
        const double width = static_cast<double>(terrain->width()) * terrain->cell_size();
        const double height = static_cast<double>(terrain->height_cells()) * terrain->cell_size();
        return std::max(1.0, width * height);
    }
    return 1.0;
}

}  // namespace

PopulationSystem::PopulationSystem(const PopulationConfig& config) noexcept
    : config_(config) {}

void refresh_population_snapshot(entt::registry& registry,
                                 PopulationMonitor& monitor,
                                 bool advance_ema) {
    SimulationWorld inline_world{registry};
    refresh_population_snapshot(registry, inline_world, monitor, advance_ema);
}

void refresh_population_snapshot(entt::registry& registry,
                                 SimulationWorld& world,
                                 PopulationMonitor& monitor,
                                 bool advance_ema) {
    PopulationSnapshot snapshot{};

    auto creatures = registry.view<MetabolismComponent>();
    snapshot.creature_count = creatures.size();

    {
        auto herbivores = registry.view<MetabolismComponent, HerbivoreTag>();
        for ([[maybe_unused]] auto entity : herbivores) {
            ++snapshot.herbivore_count;
        }
    }
    {
        auto carnivores = registry.view<MetabolismComponent, CarnivoreTag>();
        for ([[maybe_unused]] auto entity : carnivores) {
            ++snapshot.carnivore_count;
        }
    }

    auto plants = registry.view<PlantComponent>();
    plants.each([&](const PlantComponent& plant) {
        if (plant.alive) {
            ++snapshot.plant_count;
        }
    });
    if (const auto* v3 = registry.ctx().find<FloraV3View>(); v3 != nullptr && v3->world != nullptr) {
        for (const auto& p : v3->world->plants) {
            if (p.id != 0) {
                ++snapshot.plant_count;
            }
        }
    }

    const double world_area = derive_world_area(world.terrain(), monitor.config);
    snapshot.creature_density = static_cast<double>(snapshot.creature_count) / std::max(1.0, world_area);
    snapshot.herbivore_to_plant_ratio = safe_ratio(static_cast<double>(snapshot.herbivore_count),
                                                   static_cast<double>(std::max<std::size_t>(1, snapshot.plant_count)));
    snapshot.carnivore_to_herbivore_ratio = safe_ratio(static_cast<double>(snapshot.carnivore_count),
                                                       static_cast<double>(std::max<std::size_t>(1, snapshot.herbivore_count)));

    snapshot.below_min_viable = snapshot.creature_count < monitor.config.min_viable_population;
    snapshot.above_soft_capacity = snapshot.creature_count > monitor.config.max_carry_capacity;
    snapshot.above_hard_cap = snapshot.creature_count > monitor.config.hard_cap;

    if (advance_ema) {
        const double alpha = 2.0 / static_cast<double>(std::max<std::size_t>(2, monitor.config.monitor_ema_window) + 1);
        const double x = static_cast<double>(snapshot.creature_count);
        if (!monitor.ema_initialized) {
            monitor.ema_count = x;
            monitor.ema_count_sq = x * x;
            monitor.ema_initialized = true;
        } else {
            monitor.ema_count = alpha * x + (1.0 - alpha) * monitor.ema_count;
            monitor.ema_count_sq = alpha * (x * x) + (1.0 - alpha) * monitor.ema_count_sq;
        }
    }

    snapshot.ema_creature_count = monitor.ema_count;
    snapshot.population_stability_index = std::max(0.0, monitor.ema_count_sq - monitor.ema_count * monitor.ema_count);

    monitor.latest = snapshot;
}

void PopulationSystem::ensure_monitor_state(SimulationWorld& world) {
    world.ensure_population_state(config_);
}

void PopulationSystem::tick(SimulationContext& context) {
    auto& world = context.world();
    ensure_monitor_state(world);
    auto* monitor_ptr = world.population_monitor();
    if (monitor_ptr == nullptr) {
        return;
    }
    auto& monitor = *monitor_ptr;
    monitor.config = config_;

    ++local_tick_;
    monitor.update_tick = local_tick_;
    refresh_population_snapshot(context.registry(), world, monitor, true);

    if (monitor.latest.below_min_viable) {
        ++monitor.below_min_streak_ticks;
    } else {
        monitor.below_min_streak_ticks = 0;
    }
}

}  // namespace evolution::sim
