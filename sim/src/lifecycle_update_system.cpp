#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/reproduction.h"

#include <limits>

#include <spdlog/spdlog.h>

#include "evolution/sim/simulation_context.h"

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
                    std::size_t module_count) {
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
    if (lifecycle.base_max_energy > 0.0) {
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

}  // namespace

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
                    ApplyLifeStage(*stage, lifecycle, metabolism, module_count);
                    lifecycle_energy_adjustment += metabolism.energy - energy_before;
                }
            }
        } else {
            EnsureGateMultipliers(lifecycle, module_count);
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
}

}  // namespace evolution::sim
