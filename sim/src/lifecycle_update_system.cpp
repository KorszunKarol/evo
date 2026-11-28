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

[[nodiscard]] double FirstBreedingAge(const evolution::genome::Genome& genome) noexcept {
    if (const auto* stages = genome.life_stages()) {
        for (std::uint32_t i = 0; i < stages->size(); ++i) {
            const auto* stage = stages->Get(i);
            if (stage != nullptr && stage->reproduction_allowed()) return static_cast<double>(stage->age());
        }
    }
    return 0.0;
}

}  // namespace

LifecycleUpdateSystem::LifecycleUpdateSystem(genetics::GenomeStorage& storage) noexcept
    : storage_(storage) {}

void LifecycleUpdateSystem::tick(SimulationContext& context) {
    namespace bio = biomechanics_v2;
    auto& registry = context.registry();
    const double dt = context.fixed_dt();
    const auto* tuning = context.world().evolution_tuning();
    const double basal_rate_scale = tuning != nullptr ? tuning->basal_rate_scale : EvolutionTuning{}.basal_rate_scale;
    for (auto [entity, brain, handle, metabolism, lifecycle, body] :
         registry.view<BrainComponent, GenomeHandleComponent, MetabolismComponent, LifecycleComponent,
                       BiomechanicsV2>().each()) {
        auto* reproduction = registry.try_get<ReproductionComponent>(entity);
        const bool was_reproduction_allowed = lifecycle.reproduction_allowed;
        const auto* genome = storage_.get(handle.id);
        if (genome == nullptr) {
            spdlog::warn("LifecycleUpdateSystem: missing genome id {}", handle.id);
            continue;
        }

        // Biological aging proceeds every tick, independent of brain update cadence.
        lifecycle.age += dt;
        metabolism.age = lifecycle.age;
        const auto* life_stages = genome->life_stages();
        if (life_stages != nullptr) {
            for (std::uint32_t idx = 0; idx < life_stages->size(); ++idx) {
                const auto* stage = life_stages->Get(idx);
                if (stage != nullptr && lifecycle.age + 1e-6 >= static_cast<double>(stage->age())) {
                    lifecycle.stage_index = idx;
                }
            }
        }

        // Soma grows toward the age schedule, then brood toward one birth mass, both built from
        // gut food and charge. Construction converts at 80% efficiency. Two parents fund a newborn
        // together, so half a birth mass of brood is enough to court; brood keeps growing to a
        // full birth mass, which can cover a smaller partner's share.
        auto& budget = body.budget;
        const int adult = static_cast<int>(std::round(1000.0 * budget.allocation.adult_kg));
        const double maturity = bio::lifespan(FirstBreedingAge(*genome), budget.allocation.adult_kg);
        const double age_fraction = maturity > 0.0 ? std::min(1.0, lifecycle.age / maturity) : 1.0;
        const int target = body.birth_g + static_cast<int>((adult - body.birth_g) * age_fraction);
        const bool soma_grown = budget.grams >= adult;
        const int needed = soma_grown ? body.birth_g - budget.brood_g : target - budget.grams;
        constexpr bio::Count cost_per_gram = bio::tissue_energy * 5 / 4;
        const auto reserve = bio::capacity(budget.grams, budget.allocation) / 10;
        const int affordable = static_cast<int>(std::max<bio::Count>(0, budget.charge_uJ - reserve) / cost_per_gram);
        const int build = std::max(0, std::min({needed, body.food_g, affordable}));
        if (build > 0) {
            body.food_g -= build;
            budget.charge_uJ -= build * cost_per_gram;
            if (soma_grown) budget.brood_g += build;
            else budget.grams += build;
            const auto heat = build * (cost_per_gram - bio::tissue_energy);
            body.heat_uJ += heat;
            refresh_biomechanics(registry, entity, body, basal_rate_scale);
            context.world().energy_economy().record_storage_effect(
                EnergyFlowKind::MetabolicDissipation, -bio::energy_units(heat));
        }
        const auto* stage = life_stages != nullptr && lifecycle.stage_index < life_stages->size()
            ? life_stages->Get(lifecycle.stage_index) : nullptr;
        lifecycle.reproduction_allowed = (stage == nullptr || stage->reproduction_allowed()) &&
            budget.grams >= adult && budget.brood_g >= (body.birth_g + 1) / 2;
        if (reproduction != nullptr) {
            if (!lifecycle.reproduction_allowed) {
                reproduction->timer = std::numeric_limits<double>::infinity();
            } else if (!was_reproduction_allowed) {
                reproduction->timer = std::max(0.0, reproduction->cooldown);
            }
        }
    }
}

}  // namespace evolution::sim
