#include "evolution/sim/derived_state_refresh_system.h"

#include <algorithm>

#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/environment/feeding_interaction.h"

namespace evolution::sim {

DerivedStateRefreshSystem::DerivedStateRefreshSystem(Mode mode,
                                                     PopulationConfig population_config,
                                                     std::uint32_t vision_interval_ticks,
                                                     std::uint32_t brain_interval_ticks) noexcept
    : mode_(mode),
      population_config_(population_config),
      vision_interval_ticks_(std::max<std::uint32_t>(1, vision_interval_ticks)),
      brain_interval_ticks_(std::max<std::uint32_t>(1, brain_interval_ticks)) {}

void DerivedStateRefreshSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto& world = context.world();
    const double dt = context.fixed_dt();

    if (auto* plant_index = world.plant_spatial_index()) {
        plant_index->rebuild(registry);
    }
    if (auto* creature_index = world.creature_spatial_index()) {
        creature_index->rebuild(registry);
    }
    world.ensure_hot_frame_tables();
    if (auto* creature_table = world.creature_frame_table()) {
        rebuild_creature_frame_table(registry, *creature_table, vision_interval_ticks_,
                                     brain_interval_ticks_, world.creature_spatial_index());
    }
    if (auto* plant_table = world.plant_frame_table()) {
        rebuild_plant_frame_table(registry, *plant_table, world.plant_spatial_index());
    }

    // Populate value-only feeding buffers from the already rebuilt hot tables.
    // This is preparation for snapshot-parity feeding; the legacy resolver does
    // not consume these buffers yet.
    if (auto* ai = context.ai_state(); ai != nullptr) {
        ai->clear_feeding_buffers();
        if (const auto* plant_table = world.plant_frame_table(); plant_table != nullptr) {
            ai->feeding_foods.reserve(plant_table->size());
            ai->feeding_contacts.reserve(plant_table->size());
            ai->feeding_foods.resize(plant_table->size());
            auto fill_food = [&](std::size_t i) {
                ai->feeding_foods[i] = FoodRecord{
                    .stable_id = plant_table->stable_id[i],
                    .entity = plant_table->entity[i],
                    .position = Vec3{plant_table->pos_x[i], plant_table->pos_y[i], plant_table->pos_z[i]},
                    .radius = plant_table->radius[i],
                    .energy = plant_table->energy[i],
                    .nitrogen = registry.try_get<PlantComponent>(plant_table->entity[i]) != nullptr
                        ? static_cast<float>(registry.get<PlantComponent>(plant_table->entity[i]).nitrogen)
                        : 0.0F,
                    .species_id = plant_table->species_id[i],
                    .alive = registry.valid(plant_table->entity[i]),
                };
            };
            if (auto* jobs = context.jobs(); jobs != nullptr && plant_table->size() >= 64U) {
                jobs->parallel_for(plant_table->size(), 64U, fill_food);
            } else {
                for (std::size_t i = 0; i < plant_table->size(); ++i) fill_food(i);
            }
        }
        if (const auto* creature_table = world.creature_frame_table(); creature_table != nullptr) {
            ai->feeding_consumers.reserve(creature_table->size());
            ai->feeding_proposals.reserve(creature_table->size() * 2U);
            ai->feeding_outcomes.reserve(creature_table->size() * 2U);
            ai->feeding_consumers.resize(creature_table->size());
            auto fill_consumer = [&](std::size_t i) {
                const auto entity = creature_table->entity[i];
                const auto* intent = registry.try_get<FeedingIntent>(entity);
                if (intent == nullptr) {
                    ai->feeding_consumers[i] = ConsumerRecord{.entity = entt::null};
                    return;
                }
                const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
                ai->feeding_consumers[i] = ConsumerRecord{
                    .stable_id = creature_table->stable_id[i],
                    .entity = entity,
                    .position = Vec3{creature_table->pos_x[i], creature_table->pos_y[i], creature_table->pos_z[i]},
                    .reach = static_cast<float>(intent->reach),
                    .capacity = metabolism != nullptr ? static_cast<float>(metabolism->max_energy - metabolism->energy) : 0.0F,
                    .intent = *intent,
                };
            };
            if (auto* jobs = context.jobs(); jobs != nullptr && creature_table->size() >= 64U) {
                jobs->parallel_for(creature_table->size(), 64U, fill_consumer);
            } else {
                for (std::size_t i = 0; i < creature_table->size(); ++i) fill_consumer(i);
            }
        }
    }

    const auto* biome_map = world.biome_map();
    const auto* water_map = world.water_map();
    auto ecology_view = registry.view<TransformComponent, EcologySignatureComponent>();
    for (auto entity : ecology_view) {
        const auto& transform = ecology_view.get<TransformComponent>(entity);
        auto& signature = ecology_view.get<EcologySignatureComponent>(entity);
        if (water_map != nullptr) {
            const WaterZone zone = classify_water_zone(*water_map, transform.position.x, transform.position.z);
            if (zone != WaterZone::Terrestrial) {
                signature.time_near_water += dt;
            }
        }
        if (biome_map != nullptr) {
            const auto biome = static_cast<std::size_t>(biome_map->sample(transform.position.x,
                                                                          transform.position.z));
            if (biome < 4) {
                signature.time_by_biome[biome] += dt;
            }
        }
    }

    if (mode_ == Mode::SpatialAndPopulation) {
        world.ensure_population_state(population_config_);
        auto* monitor_ptr = world.population_monitor();
        if (monitor_ptr == nullptr) {
            return;
        }
        auto& monitor = *monitor_ptr;
        monitor.config = population_config_;
        refresh_population_snapshot(registry, world, monitor, false);
    }
}

}  // namespace evolution::sim
