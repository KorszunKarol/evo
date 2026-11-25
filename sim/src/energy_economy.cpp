#include "evolution/sim/energy_economy.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/optics.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <string>

#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/carcass_system.h"

namespace evolution::sim {

EnergyStockSnapshot
capture_legacy_energy_stocks(const entt::registry& registry, bool include_gut_seeds) noexcept {
    EnergyStockSnapshot snapshot{};
    const auto creature_view = registry.view<MetabolismComponent>();
    const auto* optical_stock = registry.storage<RawOpticsComponent>();
    const auto* biomechanics = registry.storage<BiomechanicsV2>();
    for (const entt::entity entity : creature_view) {
        const auto& metabolism = creature_view.get<MetabolismComponent>(entity);
        snapshot.creature_metabolic += metabolism.energy;
        if (optical_stock != nullptr && optical_stock->contains(entity)) {
            snapshot.tissue_stored += kOralEnergyQuantum * optical_stock->get(entity).gland_charge;
        }
        if (const auto* digestion = registry.try_get<DigestionComponent>(entity)) {
            snapshot.creature_gut_substrate += digestion->total_substrate();
        }
        if (const auto* body = registry.try_get<BodyBiomassComponent>(entity)) {
            snapshot.tissue_stored += kTissueEnergyPerKg * body->tissue_kg;
        }
        if (biomechanics != nullptr && biomechanics->contains(entity)) {
            const auto& body = biomechanics->get(entity);
            snapshot.tissue_stored += biomechanics_v2::energy_units(
                (body.budget.grams + body.budget.brood_g) * biomechanics_v2::tissue_energy);
        }
        ++snapshot.creature_count;
    }

    const auto plant_view = registry.view<PlantComponent>();
    for (const entt::entity entity : plant_view) {
        const auto& plant = plant_view.get<PlantComponent>(entity);
        snapshot.plant_stored +=
            std::max(0.0, plant.energy) +
            std::max(0.0, plant.resprout_reserve_energy);
        ++snapshot.plant_count;
    }
    if (const auto* carcasses = registry.ctx().find<CarcassField*>()) {
        snapshot.carcass_stored = (*carcasses)->stock();
    }
    if (include_gut_seeds) {
        for (const auto [entity, gut] : registry.view<GutSeedComponent>().each()) {
            for (std::uint8_t i = 0; i < gut.count; ++i) snapshot.gut_seed_stored += gut.packets[i].energy;
        }
    }
    return snapshot;
}

NitrogenStockSnapshot capture_nitrogen_stocks(
    const entt::registry& registry, const SoilVolume* soil, bool include_gut_seeds) noexcept {
    NitrogenStockSnapshot snapshot{};
    snapshot.soil_mineral = soil != nullptr ? soil->total_nitrogen() : 0.0;
    const auto plant_view = registry.view<PlantComponent>();
    for (const entt::entity entity : plant_view) {
        const auto& plant = plant_view.get<PlantComponent>(entity);
        snapshot.plant_stored +=
            std::max(0.0, plant.nitrogen) +
            std::max(0.0, plant.resprout_reserve_nitrogen);
    }
    const auto digestion_view = registry.view<DigestionComponent>();
    for (const entt::entity entity : digestion_view) {
        snapshot.creature_gut += std::max(
            0.0, digestion_view.get<DigestionComponent>(entity).total_nitrogen());
    }
    if (const auto* field = registry.ctx().find<CarcassField*>(); field != nullptr && (*field)->biomechanics_v2) {
        for (const auto& corpse : (*field)->carcasses) snapshot.creature_gut += corpse.nitrogen;
    }
    if (include_gut_seeds) {
        for (const auto [entity, gut] : registry.view<GutSeedComponent>().each()) {
            for (std::uint8_t i = 0; i < gut.count; ++i) snapshot.gut_seed += gut.packets[i].nitrogen;
        }
    }
    return snapshot;
}

void EnergyEconomyState::begin_tick(
    std::uint64_t tick,
    const EnergyStockSnapshot& opening,
    NitrogenStockSnapshot opening_nitrogen) noexcept {
    frame_ = {};
    frame_.tick = tick;
    frame_.opening = opening;
    frame_.opening_nitrogen = opening_nitrogen;
    frame_.opening_discontinuity = has_previous_closing_
                                      ? opening.total_stored() - previous_closing_total_
                                      : 0.0;
    frame_.nitrogen_opening_discontinuity =
        has_previous_closing_nitrogen_
            ? opening_nitrogen.total_stored() -
                  previous_closing_nitrogen_total_
            : 0.0;
    frame_.started = true;
}

void EnergyEconomyState::record_storage_effect(
    EnergyFlowKind kind, double signed_amount) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    if (!frame_.started || frame_.finalized ||
        index >= frame_.tracked_storage_effects.size() || !std::isfinite(signed_amount)) {
        return;
    }
    frame_.tracked_storage_effects[index] += signed_amount;
    if (signed_amount < 0.0 &&
        (kind == EnergyFlowKind::MetabolicDissipation ||
         kind == EnergyFlowKind::LocomotionDissipation ||
         kind == EnergyFlowKind::HydrationDissipation ||
         kind == EnergyFlowKind::DiseaseDissipation)) {
        frame_.metabolic_movement_expenditure -= signed_amount;
    }
}

void EnergyEconomyState::record_primary_production(
    double energy, double nitrogen_uptake) noexcept {
    if (!frame_.started || frame_.finalized) {
        return;
    }
    frame_.primary_production += std::max(0.0, energy);
    frame_.nutrient_uptake += std::max(0.0, nitrogen_uptake);
}

void EnergyEconomyState::record_consumer_demand(double energy) noexcept {
    if (frame_.started && !frame_.finalized) {
        frame_.consumer_demand += std::max(0.0, energy);
    }
}

void EnergyEconomyState::set_edible_biomass_local_demand_ratio(
    double ratio) noexcept {
    if (frame_.started && !frame_.finalized) {
        frame_.edible_biomass_local_demand_ratio =
            std::isfinite(ratio) ? std::max(0.0, ratio) : 0.0;
    }
}

void EnergyEconomyState::record_assimilation(
    double energy, double nitrogen_return) noexcept {
    if (!frame_.started || frame_.finalized) {
        return;
    }
    const double assimilated = std::max(0.0, energy);
    frame_.assimilated_energy += assimilated;
    record_nutrient_return(nitrogen_return);
    cumulative_assimilated_energy_ += assimilated;
}

void EnergyEconomyState::record_nutrient_return(double nitrogen) noexcept {
    if (frame_.started && !frame_.finalized) {
        frame_.nutrient_return += std::max(0.0, nitrogen);
    }
}

void EnergyEconomyState::record_external_nitrogen_input(
    double nitrogen) noexcept {
    if (frame_.started && !frame_.finalized) {
        frame_.external_nitrogen_input += std::max(0.0, nitrogen);
    }
}

void EnergyEconomyState::record_nitrogen_export(double nitrogen) noexcept {
    if (frame_.started && !frame_.finalized) {
        frame_.nitrogen_export += std::max(0.0, nitrogen);
    }
}

void EnergyEconomyState::record_reproductive_investment(double energy) noexcept {
    if (!frame_.started || frame_.finalized) {
        return;
    }
    const double investment = std::max(0.0, energy);
    frame_.reproductive_investment += investment;
    cumulative_reproductive_investment_ += investment;
}

void EnergyEconomyState::finalize_tick(
    const EnergyStockSnapshot& closing,
    NitrogenStockSnapshot closing_nitrogen) noexcept {
    if (!frame_.started) {
        return;
    }
    frame_.closing = closing;
    frame_.closing_nitrogen = closing_nitrogen;
    frame_.observed_storage_delta =
        closing.total_stored() - frame_.opening.total_stored();
    for (const double effect : frame_.tracked_storage_effects) {
        frame_.tracked_storage_delta += effect;
    }
    frame_.closure_error =
        frame_.observed_storage_delta - frame_.tracked_storage_delta;
    frame_.observed_nitrogen_delta =
        closing_nitrogen.total_stored() -
        frame_.opening_nitrogen.total_stored();
    frame_.nitrogen_closure_error =
        frame_.observed_nitrogen_delta - frame_.external_nitrogen_input +
        frame_.nitrogen_export;
    frame_.cumulative_assimilated_energy = cumulative_assimilated_energy_;
    frame_.cumulative_reproductive_investment =
        cumulative_reproductive_investment_;
    const double demand_production_ratio = frame_.primary_production > 0.0
                                               ? frame_.consumer_demand /
                                                     frame_.primary_production
                                               : (frame_.consumer_demand > 0.0
                                                      ? std::numeric_limits<double>::infinity()
                                                      : 0.0);
    if (!recovery_active_ && demand_production_ratio >= 1.5) {
        recovery_active_ = true;
        recovery_reference_biomass_ = frame_.opening.plant_stored;
        recovery_start_tick_ = frame_.tick;
        recovery_sustained_ticks_ = 0;
    }
    if (recovery_active_) {
        if (demand_production_ratio >= 1.5) {
            recovery_reference_biomass_ = std::max(
                recovery_reference_biomass_, frame_.opening.plant_stored);
            recovery_sustained_ticks_ = 0;
        } else if (demand_production_ratio < 1.0 &&
                   (recovery_reference_biomass_ <= 0.0 ||
                    frame_.closing.plant_stored >=
                        0.9 * recovery_reference_biomass_)) {
            ++recovery_sustained_ticks_;
            if (recovery_sustained_ticks_ >= 60U) {
                last_recovery_ticks_ = static_cast<double>(
                    frame_.tick - recovery_start_tick_ + 1U);
                recovery_active_ = false;
                recovery_sustained_ticks_ = 0;
            }
        } else {
            recovery_sustained_ticks_ = 0;
        }
    }
    frame_.resource_recovery_ticks = last_recovery_ticks_;
    frame_.resource_recovery_active = recovery_active_;
    frame_.finalized = true;
    previous_closing_total_ = closing.total_stored();
    has_previous_closing_ = true;
    previous_closing_nitrogen_total_ = closing_nitrogen.total_stored();
    has_previous_closing_nitrogen_ = true;
}

}  // namespace evolution::sim
