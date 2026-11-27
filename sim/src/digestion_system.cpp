#include "evolution/sim/digestion_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"

#include <algorithm>

#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/flora_v3_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {

namespace {

/// Dung nitrogen goes to FloraV3's mineral store while it is on (an export from the animal
/// ledger), else to the legacy soil volume. Returns what the soil volume accepted.
double return_mineral_nitrogen(entt::registry& registry, SimulationWorld& world,
                               const Vec3& position,
                               double amount) noexcept {
    if (return_nitrogen_to_flora_v3(registry, position.x, position.z, amount)) return 0.0;
    if (auto* volume = world.soil_volume()) {
        return volume->add_nitrogen_at(position, amount);
    }
    return 0.0;
}

}  // namespace

void DigestionSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto view = registry.view<DigestionComponent, MetabolismComponent>();
    const double dt = context.fixed_dt();
    const auto* species_registry = context.world().plant_species_registry();
    const EcologicalTraitComponent default_ecology{};
    const PlantSpeciesTraits default_plant{};
    const auto* tuning = context.world().evolution_tuning();
    const bool plant_defences = tuning == nullptr || tuning->enable_plant_defense_costs;
    double digestion_storage_delta = 0.0;
    double assimilated_energy = 0.0;
    double returned_nitrogen = 0.0;
    double exported_nitrogen = 0.0;
    auto& world = context.world();

    for (const entt::entity entity : view) {
        auto& digestion = view.get<DigestionComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto* ecology = registry.try_get<EcologicalTraitComponent>(entity);
        if (ecology == nullptr) {
            ecology = &default_ecology;
        }
        double remaining_power = std::max(0.0, digestion.digestion_rate) * dt;
        double reserve_capacity =
            std::max(0.0, metabolism.max_energy - metabolism.energy);

        const std::size_t lane_count = digestion.substrate_by_plant_species.size();
        const std::size_t start_lane = digestion.digestion_cursor % lane_count;
        for (std::size_t lane_offset = 0;
             lane_offset < lane_count;
             ++lane_offset) {
            const std::size_t species_id = (start_lane + lane_offset) % lane_count;
            if (remaining_power <= 0.0 || reserve_capacity <= 0.0) {
                break;
            }
            double& substrate = digestion.substrate_by_plant_species[species_id];
            double& nitrogen = digestion.nitrogen_by_plant_species[species_id];
            const PlantSpeciesTraits& template_plant =
                species_registry != nullptr
                    ? species_registry->get(static_cast<std::uint8_t>(species_id)).traits
                    : default_plant;
            const PlantSpeciesTraits plant =
                plant_defences ? template_plant : without_plant_defences(template_plant);
            const double lane_efficiency = digestion.efficiency_by_plant_species[species_id];
            const double efficiency = lane_efficiency > 0.0
                                          ? lane_efficiency
                                          : compute_v2_assimilation_efficiency(*ecology, plant);
            const double substrate_before = substrate;
            const double raw_consumed = std::min(
                {std::max(0.0, substrate),
                 remaining_power,
                 reserve_capacity / efficiency});
            if (raw_consumed <= 0.0) {
                continue;
            }
            const double reserve_credit =
                std::min(reserve_capacity, raw_consumed * efficiency);
            substrate -= raw_consumed;
            metabolism.energy += reserve_credit;
            remaining_power -= raw_consumed;
            reserve_capacity -= reserve_credit;
            digestion_storage_delta += reserve_credit - raw_consumed;
            assimilated_energy += reserve_credit;
            if (const auto* transform =
                    registry.try_get<TransformComponent>(entity);
                transform != nullptr && substrate_before > 0.0 &&
                nitrogen > 0.0) {
                const double released = std::min(
                    nitrogen, nitrogen * raw_consumed / substrate_before);
                const double accepted = return_mineral_nitrogen(
                    registry, world, transform->position, released);
                nitrogen = std::max(0.0, nitrogen - released);
                returned_nitrogen += accepted;
                exported_nitrogen += std::max(0.0, released - accepted);
            }
            if (auto* ledger =
                    registry.try_get<EcologicalFitnessLedgerComponent>(entity)) {
                const std::uint8_t bucket = species_registry != nullptr
                                                ? resource_bucket_for_species(
                                                      species_registry->get(static_cast<std::uint8_t>(species_id)))
                                                : 0U;
                ledger->net_resource_energy[bucket] += reserve_credit;
            }
        }
        digestion.digestion_cursor = static_cast<std::uint8_t>(
            (start_lane + 1U) % lane_count);
    }

    world.energy_economy().record_storage_effect(
        EnergyFlowKind::DigestionDissipation, digestion_storage_delta);
    world.energy_economy().record_assimilation(
        assimilated_energy, returned_nitrogen);
    world.energy_economy().record_nitrogen_export(exported_nitrogen);
}

}  // namespace evolution::sim
