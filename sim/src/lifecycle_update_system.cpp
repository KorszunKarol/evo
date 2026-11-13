#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <limits>

#include <spdlog/spdlog.h>

#include "evolution/sim/simulation_context.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_world.h"
#include "genome_generated.h"

namespace evolution::sim {

namespace {

void EnsureGateMultipliers(LifecycleComponent& lifecycle, std::size_t module_count) noexcept {
    if (lifecycle.gate_multipliers.size() != module_count) {
        lifecycle.gate_multipliers.assign(module_count, 1.0);
    }
}

void ApplyLifeStage(const evolution::genome::LifeStage& stage,
                    LifecycleComponent& lifecycle,
                    MetabolismComponent& metabolism,
                    std::size_t module_count,
                    bool paid_body) {
    lifecycle.energy_scale = stage.energy_scale();
    lifecycle.size_scale = stage.size_scale();
    lifecycle.reproduction_allowed = stage.reproduction_allowed();
    lifecycle.gate_multipliers.assign(module_count, 1.0);
    if (const auto* gates = stage.gate_multipliers()) {
        const std::size_t count = std::min<std::size_t>(gates->size(), module_count);
        for (std::size_t i = 0; i < count; ++i) {
            lifecycle.gate_multipliers[i] = std::clamp(static_cast<double>((*gates)[i]), 0.0, 2.0);
        }
    }
    if (lifecycle.base_max_energy > 0.0 && !paid_body) {  // paid bodies: capacity follows tissue
        const double stored_energy = metabolism.energy;
        metabolism.max_energy = std::max(1.0, lifecycle.base_max_energy * lifecycle.energy_scale);
        // Capacity is not stored energy. Growth must be funded by later resource
        // transfers; shrinking capacity may only discard the explicit overflow.
        metabolism.energy = std::clamp(stored_energy, 0.0, metabolism.max_energy);
    }
    if (lifecycle.base_basal_rate > 0.0) {
        const double stage_metabolic_scale =
            std::clamp(lifecycle.energy_scale * lifecycle.size_scale, 0.35, 1.25);
        metabolism.basal_rate = std::max(0.01, lifecycle.base_basal_rate * stage_metabolic_scale);
    }
}

[[nodiscard]] double FirstBreedingAge(const evolution::genome::Genome& genome) noexcept {
    if (const auto* stages = genome.life_stages()) {
        for (std::uint32_t i = 0; i < stages->size(); ++i) {
            const auto* stage = stages->Get(i);
            if (stage != nullptr && stage->reproduction_allowed()) return static_cast<double>(stage->age());
        }
    }
    return 0.0;
}

[[nodiscard]] double FirstStageEnergyScale(const evolution::genome::Genome& genome) noexcept {
    const auto* stages = genome.life_stages();
    if (stages == nullptr || stages->size() == 0 || stages->Get(0) == nullptr) return 1.0;
    return std::clamp(static_cast<double>(stages->Get(0)->energy_scale()), 0.05, 1.0);
}

/// Grows tissue toward the age-scheduled target, paid from the reserve above a 10% floor.
/// Returns the construction heat. Sets capacity from paid tissue.
double GrowPaidBody(BodyBiomassComponent& body, LifecycleComponent& lifecycle, MetabolismComponent& metabolism,
                    double dt) noexcept {
    double heat = 0.0;
    const double span = body.adult_kg - body.birth_kg;
    if (body.tissue_kg < body.adult_kg && span > 0.0) {
        const double scheduled =
            body.adult_age_s > 0.0 ? body.birth_kg + span * std::min(1.0, lifecycle.age / body.adult_age_s) : body.adult_kg;
        const double max_rate = body.adult_age_s > 0.0 ? span / body.adult_age_s : span;
        const double affordable = kTissueConstructionEfficiency *
                                  std::max(0.0, metabolism.energy - 0.1 * metabolism.max_energy) / kTissueEnergyPerKg;
        const double grow = std::max(0.0, std::min({scheduled - body.tissue_kg, max_rate * dt, affordable,
                                                    body.adult_kg - body.tissue_kg}));
        if (grow > 0.0) {
            const double cost = kTissueEnergyPerKg * grow / kTissueConstructionEfficiency;
            metabolism.energy -= cost;
            body.tissue_kg += grow;
            heat = cost - kTissueEnergyPerKg * grow;
        }
    }
    if (lifecycle.base_max_energy > 0.0 && body.adult_kg > 0.0) {
        metabolism.max_energy = std::max(1.0, lifecycle.base_max_energy * body.tissue_kg / body.adult_kg);
    }
    return heat;
}

}  // namespace

void InitPaidBody(entt::registry& registry, entt::entity entity, const evolution::genome::Genome& genome,
                  double tissue_kg) {
    const auto& lifecycle = registry.get<LifecycleComponent>(entity);
    const double adult_kg = lifecycle.base_max_energy / kCapacityPerTissueKg;
    registry.emplace_or_replace<BodyBiomassComponent>(
        entity, BodyBiomassComponent{.tissue_kg = std::clamp(tissue_kg, 0.0, adult_kg),
                                     .adult_kg = adult_kg,
                                     .birth_kg = adult_kg * FirstStageEnergyScale(genome),
                                     .adult_age_s = FirstBreedingAge(genome)});
}

LifecycleUpdateSystem::LifecycleUpdateSystem(genetics::GenomeStorage& storage) noexcept
    : storage_(storage) {}

void LifecycleUpdateSystem::tick(SimulationContext& context) {
    auto& registry = context.registry();
    auto view = registry.view<BrainComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              LifecycleComponent>();

    const double dt = context.fixed_dt();
    double lifecycle_energy_adjustment = 0.0;
    const auto* tuning = context.world().evolution_tuning();
    const bool paid_bodies = tuning != nullptr && tuning->paid_bodies;
    double construction_heat = 0.0;

    for (auto entity : view) {
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        auto& lifecycle = view.get<LifecycleComponent>(entity);
        auto* reproduction = registry.try_get<ReproductionComponent>(entity);
        const bool was_reproduction_allowed = lifecycle.reproduction_allowed;

        const auto* genome = storage_.get(handle.id);
        if (genome == nullptr) {
            spdlog::warn("LifecycleUpdateSystem: missing genome id {}", handle.id);
            continue;
        }

        const auto* modules_fb = genome->modules();
        const std::size_t module_count =
            (modules_fb != nullptr && modules_fb->size() > 0)
                ? modules_fb->size()
                : 1;

        // Biological aging proceeds every tick, independent of brain update cadence.
        if (lifecycle.base_basal_rate <= 0.0) {
            lifecycle.base_basal_rate = metabolism.basal_rate;
        }
        lifecycle.age += dt;
        // Lifecycle owns biological age. Keep the legacy metabolism field as a
        // compatibility projection until all readers migrate.
        metabolism.age = lifecycle.age;
        const auto* life_stages = genome->life_stages();
        if (life_stages != nullptr && life_stages->size() > 0) {
            std::uint32_t desired_index = lifecycle.stage_index;
            for (std::uint32_t idx = 0; idx < life_stages->size(); ++idx) {
                const auto* stage = life_stages->Get(idx);
                if (stage != nullptr &&
                    lifecycle.age + 1e-6 >= static_cast<double>(stage->age())) {
                    desired_index = idx;
                }
            }
            if (desired_index != lifecycle.stage_index || lifecycle.gate_multipliers.empty()) {
                lifecycle.stage_index = desired_index;
                const auto* stage = life_stages->Get(desired_index);
                if (stage != nullptr) {
                    const double energy_before = metabolism.energy;
                    ApplyLifeStage(*stage, lifecycle, metabolism, module_count, paid_bodies);
                    lifecycle_energy_adjustment += metabolism.energy - energy_before;
                }
            }
        } else {
            EnsureGateMultipliers(lifecycle, module_count);
        }

        if (paid_bodies) {
            if (auto* body = registry.try_get<BodyBiomassComponent>(entity)) {
                construction_heat += GrowPaidBody(*body, lifecycle, metabolism, dt);
                // Breeding needs the current stage's permission and a fully built body.
                bool stage_allows = lifecycle.reproduction_allowed;
                if (life_stages != nullptr && lifecycle.stage_index < life_stages->size()) {
                    if (const auto* stage = life_stages->Get(lifecycle.stage_index)) {
                        stage_allows = stage->reproduction_allowed();
                    }
                }
                lifecycle.reproduction_allowed = stage_allows && body->tissue_kg >= body->adult_kg * (1.0 - 1e-9);
            }
        }
        if (reproduction != nullptr) {
            if (!lifecycle.reproduction_allowed) {
                reproduction->timer = std::numeric_limits<double>::infinity();
            } else if (!was_reproduction_allowed) {
                reproduction->timer = std::max(0.0, reproduction->cooldown);
            }
        }
    }
    context.world().energy_economy().record_storage_effect(
        EnergyFlowKind::LifecycleAdjustment, lifecycle_energy_adjustment);
    if (paid_bodies && context.tick_count() % 1800 == 0) {  // log only: growth and breeding readiness
        std::size_t n = 0, grown = 0, allowed = 0;
        double frac = 0.0, efrac = 0.0;
        for (auto [e, body, lc, m] : registry.view<BodyBiomassComponent, LifecycleComponent, MetabolismComponent>().each()) {
            ++n;
            grown += body.tissue_kg >= body.adult_kg * (1.0 - 1e-9);
            allowed += lc.reproduction_allowed;
            frac += body.tissue_kg / std::max(1e-9, body.adult_kg);
            efrac += m.energy / std::max(1e-9, m.max_energy);
        }
        spdlog::info("[paid-body t={:.0f}] n={} grown={} allowed={} mean_tissue_frac={:.3f} mean_energy_frac={:.3f}",
                     context.simulation_time(), n, grown, allowed, n ? frac / n : 0.0, n ? efrac / n : 0.0);
    }
    if (paid_bodies) {
        // Reserve to tissue stays in the stock; only the construction loss leaves it.
        context.world().energy_economy().record_storage_effect(EnergyFlowKind::MetabolicDissipation,
                                                               -construction_heat);
    }
}

}  // namespace evolution::sim
