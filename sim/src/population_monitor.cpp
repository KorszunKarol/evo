#include "evolution/sim/population_monitor.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>
#include <vector>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/adaptive_control_system.h"
#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

StateDigestCoverage PopulationSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [storage, config, seed, mode, tick] = *this;
    digest.fields(config, seed, mode, tick);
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

[[nodiscard]] Vec3 random_position_on_terrain(const Terrain& terrain, std::mt19937_64& rng) {
    std::uniform_real_distribution<double> dist_x(
        0.0, static_cast<double>(terrain.width() - 1) * terrain.cell_size());
    std::uniform_real_distribution<double> dist_z(
        0.0, static_cast<double>(terrain.height_cells() - 1) * terrain.cell_size());

    const double x = dist_x(rng);
    const double z = dist_z(rng);
    const double y = terrain.height(x, z);
    return Vec3{x, y, z};
}

}  // namespace

PopulationSystem::PopulationSystem(genetics::GenomeStorage& storage,
                                   const PopulationConfig& config,
                                   std::uint64_t genome_seed,
                                   Mode mode) noexcept
    : storage_(storage),
      config_(config),
      genome_seed_(genome_seed),
      mode_(mode) {}

void ensure_population_monitor_state(entt::registry& registry, const PopulationConfig& config) {
    SimulationWorld inline_world{registry};
    inline_world.ensure_population_state(config);
}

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

    if (mode_ != Mode::ControlOnly) {
        ++local_tick_;
        monitor.update_tick = local_tick_;
        update_snapshot(context, monitor);

        if (monitor.latest.below_min_viable) {
            ++monitor.below_min_streak_ticks;
        } else {
            monitor.below_min_streak_ticks = 0;
        }
    }

    if (mode_ != Mode::SnapshotOnly) {
        maybe_rescue(context, monitor);
        maybe_cull(context, monitor);
    }
}

void PopulationSystem::update_snapshot(SimulationContext& context, PopulationMonitor& monitor) {
    auto& world = context.world();
    refresh_population_snapshot(context.registry(), world, monitor, true);
}

void PopulationSystem::maybe_rescue(SimulationContext& context, PopulationMonitor& monitor) {
    auto& world = context.world();
    double rescue_bias = 0.0;
    std::size_t adaptive_target_min = monitor.config.min_viable_population;
    if (const auto* adaptive = world.adaptive_control_state()) {
        rescue_bias = std::clamp(adaptive->rescue_bias, -1.0, 1.0);
        if (adaptive->config.enabled) {
            adaptive_target_min = std::max(adaptive_target_min, adaptive->config.target_population_min);
        }
    }

    const double rescue_pressure = std::clamp(rescue_bias, 0.0, 1.0);
    const double adaptive_min =
        static_cast<double>(monitor.config.min_viable_population) +
        (static_cast<double>(adaptive_target_min) -
         static_cast<double>(monitor.config.min_viable_population)) *
            rescue_pressure;
    const std::size_t effective_min_viable = static_cast<std::size_t>(std::llround(
        adaptive_min * std::clamp(1.0 + 0.25 * rescue_bias, 0.75, 1.25)));
    const std::size_t effective_grace_ticks = static_cast<std::size_t>(std::llround(
        static_cast<double>(monitor.config.extinction_grace_ticks) / std::clamp(1.0 + 0.8 * rescue_bias, 0.4, 2.0)));
    const bool below_viable = monitor.latest.creature_count < effective_min_viable;
    if (!below_viable) {
        monitor.rescue_eligible_streak_ticks = 0;
        return;
    }
    ++monitor.rescue_eligible_streak_ticks;
    if (monitor.rescue_eligible_streak_ticks < effective_grace_ticks) {
        return;
    }

    const auto* terrain = world.terrain();
    if (terrain == nullptr) {
        return;
    }

    const std::uint64_t tick_nonce =
        monitor.update_tick != 0 ? monitor.update_tick : (local_tick_ + context.tick_count());
    std::mt19937_64 rng(genome_seed_ ^ (monitor.rescue_events + 0x9E3779B97F4A7C15ULL) ^ tick_nonce);

    std::size_t spawned = 0;
    const std::size_t effective_batch = static_cast<std::size_t>(std::llround(
        static_cast<double>(monitor.config.rescue_batch_size) * std::clamp(1.0 + rescue_bias, 0.5, 2.0)));
    if (effective_batch == 0) {
        monitor.rescue_eligible_streak_ticks = 0;
        return;
    }
    for (; spawned < effective_batch; ++spawned) {
        const auto genome_seed = rng();
        const genetics::GenomeId genome_id = storage_.create_random(genome_seed);
        const Vec3 position = random_position_on_terrain(*terrain, rng);
        context.commands().queue_creature_spawn(
            [this,
             genome_id,
             position,
             world = &world,
             counters = world.population_event_counters()](entt::registry& apply_registry, entt::entity entity) {
                const auto result =
                    genetics::PhenotypeBuilder::build(genome_id, apply_registry, entity, storage_, world);
                if (!result.ok) {
                    return false;
                }

                auto& transform = apply_registry.get<TransformComponent>(entity);
                transform.position = position;
                if (counters != nullptr) {
                    ++counters->births_total;
                }
                return true;
            });
    }

    monitor.below_min_streak_ticks = 0;
    monitor.rescue_eligible_streak_ticks = 0;
    ++monitor.rescue_events;
    if (auto* counters = world.population_event_counters()) {
        ++counters->rescues_total;
    }

    if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
        RescueEventData d;
        d.before_count = static_cast<std::uint32_t>(monitor.latest.creature_count);
        d.spawned = static_cast<std::uint32_t>(spawned);
        d.after_count = static_cast<std::uint32_t>(monitor.latest.creature_count + spawned);
        d.grace_ticks = static_cast<std::uint32_t>(effective_grace_ticks);
        d.effective_min_viable = static_cast<float>(effective_min_viable);
        telemetry->emit_rescue(context.simulation_time(), d);
    }
}

void PopulationSystem::maybe_cull(SimulationContext& context, PopulationMonitor& monitor) {
    auto& registry = context.registry();
    auto& world = context.world();
    double cull_bias = 0.0;
    if (const auto* adaptive = world.adaptive_control_state()) {
        cull_bias = std::clamp(adaptive->cull_bias, -1.0, 1.0);
    }
    const std::size_t effective_hard_cap = static_cast<std::size_t>(std::llround(
        static_cast<double>(monitor.config.hard_cap) * std::clamp(1.0 - 0.35 * cull_bias, 0.55, 1.5)));
    const std::size_t effective_target_cap = static_cast<std::size_t>(std::llround(
        static_cast<double>(monitor.config.target_cap) * std::clamp(1.0 - 0.35 * cull_bias, 0.55, 1.5)));

    if (monitor.latest.creature_count <= effective_hard_cap) {
        return;
    }

    struct Candidate {
        entt::entity entity{entt::null};
        double fitness{0.0};
        std::uint32_t id{0};
    };

    std::vector<Candidate> candidates;
    auto creature_view = registry.view<MetabolismComponent>();
    candidates.reserve(creature_view.size());
    for (auto entity : creature_view) {
        double fitness = std::numeric_limits<double>::infinity();
        if (const auto* fc = registry.try_get<FitnessComponent>(entity)) {
            fitness = fc->last_fitness;
        }
        candidates.push_back(Candidate{.entity = entity,
                                       .fitness = fitness,
                                       .id = static_cast<std::uint32_t>(entt::to_integral(entity))});
    }

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        if (a.fitness == b.fitness) {
            return a.id < b.id;
        }
        return a.fitness < b.fitness;
    });

    const std::size_t before_count = monitor.latest.creature_count;
    std::size_t current = before_count;
    std::size_t culled = 0;
    const std::size_t max_culls_this_tick = std::max<std::size_t>(1, monitor.config.max_culls_per_tick);
    for (const auto& c : candidates) {
        if (current <= effective_target_cap) {
            break;
        }
        if (culled >= max_culls_this_tick) {
            break;
        }
        if (registry.valid(c.entity)) {
            context.commands().queue_destroy(c.entity, [counters = world.population_event_counters()](entt::registry& apply_registry, entt::entity) {
                if (counters != nullptr) {
                    ++counters->deaths_total;
                }
            });
            --current;
            ++culled;
        }
    }

    if (culled == 0) {
        return;
    }

    ++monitor.cull_events;
    if (auto* counters = world.population_event_counters()) {
        ++counters->culls_total;
    }

    if (auto* telemetry = world.telemetry_system(); telemetry != nullptr) {
        CullEventData d;
        d.before_count = static_cast<std::uint32_t>(before_count);
        d.culled = static_cast<std::uint32_t>(culled);
        d.after_count = static_cast<std::uint32_t>(current);
        d.hard_cap = static_cast<std::uint32_t>(effective_hard_cap);
        d.target_cap = static_cast<std::uint32_t>(effective_target_cap);
        telemetry->emit_cull(context.simulation_time(), d);
    }
}

}  // namespace evolution::sim
