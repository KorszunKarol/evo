#include "evolution/sim/environment/water_ecology_system.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {

namespace {

[[nodiscard]] double Clamp01(double v) noexcept {
    return std::clamp(v, 0.0, 1.0);
}

[[nodiscard]] double Speed2d(const KinematicsComponent& k) noexcept {
    return std::sqrt(k.linear_velocity.x * k.linear_velocity.x + k.linear_velocity.z * k.linear_velocity.z);
}

[[nodiscard]] double WaterAvailability(const WaterMap* water_map,
                                       double x,
                                       double z,
                                       const PlantWaterEcologyConfig& config) noexcept {
    if (water_map == nullptr) {
        return 1.0;
    }
    const WaterZone zone = classify_water_zone(*water_map, x, z);
    if (zone == WaterZone::Aquatic) {
        return 1.0;
    }
    if (zone == WaterZone::Shoreline) {
        return 0.9;
    }
    const double radius = std::max(0.1, config.shore_recharge_radius);
    return Clamp01(1.0 - water_map->shore_distance(x, z) / radius);
}

[[nodiscard]] bool IsDrinkable(const WaterMap* water_map,
                               const Vec3& pos,
                               double reach,
                               WaterZone* out_zone,
                               double* out_depth,
                               double* out_shore_distance) noexcept {
    if (water_map == nullptr) {
        if (out_zone != nullptr) *out_zone = WaterZone::Terrestrial;
        if (out_depth != nullptr) *out_depth = 0.0;
        if (out_shore_distance != nullptr) *out_shore_distance = reach + 1.0;
        return false;
    }
    const double depth = water_map->depth(pos.x, pos.z);
    const double shore_distance = water_map->shore_distance(pos.x, pos.z);
    const WaterZone zone = classify_water_zone(*water_map, pos.x, pos.z);
    if (out_zone != nullptr) *out_zone = zone;
    if (out_depth != nullptr) *out_depth = depth;
    if (out_shore_distance != nullptr) *out_shore_distance = shore_distance;
    return depth > 0.0 || zone == WaterZone::Shoreline || shore_distance <= reach;
}

}  // namespace

void SoilWaterSystem::tick(SimulationContext& context) {
    if (!config_.enabled) {
        return;
    }
    SoilVolume* soil = context.world().soil_volume();
    if (soil == nullptr) {
        return;
    }
    const auto* water_map = context.world().water_map();
    const double dt = context.fixed_dt();
    const float max_water = static_cast<float>(std::max(0.1, config_.soil_water_max));
    const std::uint32_t interval = std::max<std::uint32_t>(1, config_.soil_update_interval_ticks);
    const std::uint64_t cadence = tick_index_++;
    const std::vector<std::uint32_t> dirty_columns = soil->drain_soil_water_active_columns();

    for (int z = 0; z < soil->depth(); ++z) {
        for (int x = 0; x < soil->width(); ++x) {
            const double world_x = static_cast<double>(x) * soil->voxel_size();
            const double world_z = static_cast<double>(z) * soil->voxel_size();
            const double water_access = WaterAvailability(water_map, world_x, world_z, config_);
            const std::uint64_t tile_index =
                static_cast<std::uint64_t>(z) * static_cast<std::uint64_t>(soil->width()) +
                static_cast<std::uint64_t>(x);
            const bool dirty =
                std::binary_search(dirty_columns.begin(),
                                   dirty_columns.end(),
                                   static_cast<std::uint32_t>(tile_index));
            const bool active = water_access > 0.0 || dirty;
            if (!active && interval > 1 && (tile_index % interval) != (cadence % interval)) {
                continue;
            }
            auto voxel = soil->at(x, 0, z);
            const double effective_dt = active || interval == 1 ? dt : dt * static_cast<double>(interval);
            const double recharge =
                (config_.rain_regen_rate + water_access * config_.rain_regen_rate * 4.0) * effective_dt;
            const double evaporation = config_.evaporation_rate * (1.0 - 0.35 * water_access) * effective_dt;
            const double next = std::clamp(static_cast<double>(voxel.water) + recharge - evaporation,
                                           0.0,
                                           static_cast<double>(max_water));
            voxel.water = static_cast<float>(next);
        }
    }
}

void HydrationSystem::tick(SimulationContext& context) {
    if (!config_.enabled) {
        return;
    }

    auto& registry = context.registry();
    const auto* water_map = context.world().water_map();
    const double dt = context.fixed_dt();
    std::vector<entt::entity> deaths;

    auto view = registry.view<TransformComponent, KinematicsComponent, MetabolismComponent, HydrationComponent>();
    for (auto entity : view) {
        const auto& transform = view.get<TransformComponent>(entity);
        const auto& kinematics = view.get<KinematicsComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        auto& hydration = view.get<HydrationComponent>(entity);
        const auto* drink = registry.try_get<DrinkIntent>(entity);

        hydration.max_water = std::max(1.0, config_.max_water);
        hydration.basal_thirst_rate = config_.basal_thirst_rate;
        hydration.movement_thirst_scale = config_.movement_thirst_scale;
        hydration.max_water = std::max(1.0, hydration.max_water);
        hydration.water = std::clamp(hydration.water, 0.0, hydration.max_water);
        hydration.last_drink_amount = 0.0;

        const double speed_norm = std::min(1.0, Speed2d(kinematics) / 12.0);
        const double thirst = std::max(0.0, hydration.basal_thirst_rate) +
                              std::max(0.0, hydration.movement_thirst_scale) * speed_norm;
        hydration.water = std::max(0.0, hydration.water - thirst * dt);

        WaterZone zone = WaterZone::Terrestrial;
        double depth = 0.0;
        double shore_distance = 0.0;
        const double reach = drink != nullptr ? drink->reach : config_.drink_reach;
        const bool drinkable = IsDrinkable(water_map, transform.position, reach, &zone, &depth, &shore_distance);
        hydration.last_water_zone = static_cast<std::uint8_t>(zone);

        const double water_frac = hydration.water / hydration.max_water;
        const double drink_threshold = drink != nullptr ? drink->drink_threshold : config_.drink_threshold;
        const double critical_threshold =
            drink != nullptr ? drink->critical_reflex_threshold : config_.critical_threshold;
        const bool wants_drink = drink == nullptr || drink->request_drink ||
                                 water_frac <= std::clamp(critical_threshold, 0.0, 1.0);

        if (drinkable && wants_drink && water_frac < std::clamp(drink_threshold, 0.0, 1.0)) {
            const double drink_rate = drink != nullptr ? drink->rate : config_.drink_rate;
            const double amount = std::min(hydration.max_water - hydration.water, std::max(0.0, drink_rate) * dt);
            if (amount > 0.0) {
                hydration.water += amount;
                hydration.last_drink_amount = amount;
                hydration.time_since_drink = 0.0;
                if (auto* signature = registry.try_get<EcologySignatureComponent>(entity)) {
                    signature->time_drinking += dt;
                }
                if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                    ledger->water_intake += amount;
                    ++ledger->drink_events;
                }
                if (auto* telemetry = context.world().telemetry_system()) {
                    telemetry->emit_drink(context.simulation_time(),
                                          DrinkEventData{
                                              .entity_id = static_cast<std::uint32_t>(entt::to_entity(entity)),
                                              .amount = amount,
                                              .hydration = hydration.water,
                                              .max_hydration = hydration.max_water,
                                              .zone = zone,
                                              .depth = depth,
                                              .shore_distance = shore_distance,
                                              .x = static_cast<float>(transform.position.x),
                                              .z = static_cast<float>(transform.position.z),
                                          });
                }
            }
        } else {
            hydration.time_since_drink += dt;
        }

        const double next_frac = hydration.water / hydration.max_water;
        hydration.dehydrated = next_frac <= std::clamp(config_.critical_threshold, 0.0, 1.0);
        if (drinkable) {
            hydration.dry_time = 0.0;
            if (auto* signature = registry.try_get<EcologySignatureComponent>(entity)) {
                signature->time_in_drinkable_water += dt;
            }
        } else if (hydration.dehydrated) {
            hydration.dry_time += dt;
        }

        if (hydration.dehydrated) {
            metabolism.energy = std::max(0.0, metabolism.energy - std::max(0.0, config_.dehydration_energy_drain) * dt);
            if (auto* health = registry.try_get<HealthComponent>(entity)) {
                health->health = std::max(0.0, health->health - std::max(0.0, config_.dehydration_damage_rate) * dt);
            }
            if (auto* signature = registry.try_get<EcologySignatureComponent>(entity)) {
                signature->time_dehydrated += dt;
            }
            if (auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                ledger->dehydration_time += dt;
            }
        }

        const bool lethal_dry = config_.lethal_dry_time_s > 0.0 && hydration.dry_time >= config_.lethal_dry_time_s;
        const bool lethal_health = registry.all_of<HealthComponent>(entity) &&
                                   registry.get<HealthComponent>(entity).health <= 0.0 &&
                                   hydration.dehydrated;
        if (lethal_dry || lethal_health) {
            deaths.push_back(entity);
        }
    }

    for (entt::entity entity : deaths) {
        if (!registry.valid(entity)) {
            continue;
        }
        if (auto* lineage_registry = context.world().lineage_registry()) {
            if (const auto* lineage = registry.try_get<LineageComponent>(entity);
                lineage != nullptr) {
                if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                    lineage_registry->record_death(lineage->lineage_id, *ledger);
                }
            }
        }

        if (auto* telemetry = context.world().telemetry_system()) {
            const auto* transform = registry.try_get<TransformComponent>(entity);
            const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
            const auto* genome = registry.try_get<GenomeHandleComponent>(entity);
            const auto* fitness = registry.try_get<FitnessComponent>(entity);
            DeathEventData d;
            d.entity_id = static_cast<std::uint32_t>(entt::to_entity(entity));
            d.genome_id = genome != nullptr ? genome->id : 0;
            d.cause = DeathCause::DEHYDRATION;
            d.age = metabolism != nullptr ? metabolism->age : 0.0;
            d.energy = metabolism != nullptr ? metabolism->energy : 0.0;
            d.max_energy = metabolism != nullptr ? metabolism->max_energy : 0.0;
            d.x = transform != nullptr ? static_cast<float>(transform->position.x) : 0.0f;
            d.z = transform != nullptr ? static_cast<float>(transform->position.z) : 0.0f;
            d.offspring_count = fitness != nullptr ? fitness->offspring_count : 0;
            d.fitness = fitness != nullptr ? fitness->last_fitness : 0.0;
            telemetry->emit_death(context.simulation_time(), d);
        }
        if (auto* counters = context.world().population_event_counters()) {
            ++counters->deaths_total;
        }
        registry.destroy(entity);
    }
}

}  // namespace evolution::sim
