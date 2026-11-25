#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/reproduction.h"

#include <algorithm>
#include <cmath>
#include "evolution/sim/biomechanics_runtime.h"
#include <limits>

#include <spdlog/spdlog.h>

#include "evolution/sim/simulation_context.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/simulation_world.h"
#include "genome_generated.h"

namespace evolution::sim {

namespace {

void ApplyLifeStage(const evolution::genome::LifeStage& stage,
                    LifecycleComponent& lifecycle,
                    MetabolismComponent& metabolism,
                    bool paid_body) {
    lifecycle.energy_scale = stage.energy_scale();
    lifecycle.size_scale = stage.size_scale();
    lifecycle.reproduction_allowed = stage.reproduction_allowed();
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
            if (desired_index != lifecycle.stage_index) {
                lifecycle.stage_index = desired_index;
                const auto* stage = life_stages->Get(desired_index);
                if (stage != nullptr) {
                    const double energy_before = metabolism.energy;
                    if (registry.all_of<BiomechanicsV2>(entity)) {
                        lifecycle.reproduction_allowed = stage->reproduction_allowed();
                    } else {
                        ApplyLifeStage(*stage, lifecycle, metabolism, paid_bodies);
                    }
                    lifecycle_energy_adjustment += metabolism.energy - energy_before;
                }
            }
        }

        if (auto* body = registry.try_get<BiomechanicsV2>(entity)) {
            namespace bio = biomechanics_v2;
            auto& budget = body->budget;
            const int adult = static_cast<int>(std::round(1000.0 * budget.allocation.adult_kg));
            const double maturity = bio::lifespan(FirstBreedingAge(*genome), budget.allocation.adult_kg);
            const double age_fraction = maturity > 0.0 ? std::min(1.0, lifecycle.age / maturity) : 1.0;
            const int target = body->birth_g + static_cast<int>((adult - body->birth_g) * age_fraction);
            const bool soma_grown = budget.grams >= adult;
            const int needed = soma_grown ? body->birth_g - budget.brood_g : target - budget.grams;
            // Construction converts at 80% efficiency. Mineral and charge must both exist.
            constexpr bio::Count cost_per_gram = bio::tissue_energy * 5 / 4;
            const auto reserve = bio::capacity(budget.grams, budget.allocation) / 10;
            const int affordable = static_cast<int>(std::max<bio::Count>(0, budget.charge_uJ - reserve) / cost_per_gram);
            const int build = std::max(0, std::min({needed, body->food_g, affordable}));
            if (build > 0) {
                body->food_g -= build;
                budget.charge_uJ -= build * cost_per_gram;
                if (soma_grown) budget.brood_g += build;
                else budget.grams += build;
                const auto heat = build * (cost_per_gram - bio::tissue_energy);
                body->heat_uJ += heat;
                refresh_biomechanics(registry, entity, *body, tuning->basal_rate_scale);
                context.world().energy_economy().record_storage_effect(
                    EnergyFlowKind::MetabolicDissipation, -bio::energy_units(heat));
            }
            const auto* stage = life_stages != nullptr && lifecycle.stage_index < life_stages->size()
                ? life_stages->Get(lifecycle.stage_index) : nullptr;
            lifecycle.reproduction_allowed = (stage == nullptr || stage->reproduction_allowed()) &&
                budget.grams >= adult && budget.brood_g >= body->birth_g;
        } else if (paid_bodies) {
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
