#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/brain_neural_kernel.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/temporal_bucketer.h"
#include "brain/legacy_brain_step.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

#include <spdlog/spdlog.h>

namespace evolution::sim {

void BrainInferenceSystem::tick(SimulationContext& context) {
    const auto timing_begin = std::chrono::steady_clock::now();
    double neural_ms = 0.0;
    double output_ms = 0.0;
    double telemetry_ms = 0.0;
    auto& registry = context.registry();
    auto& world = context.world();
    auto& decisions = context.decisions();
    auto view = registry.view<BrainComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              KinematicsComponent,
                              TransformComponent,
                              LifecycleComponent>();

    const Terrain* terrain = world.terrain();
    const SoilVolume* soil = world.soil_volume();
    const double global_density =
        std::clamp(static_cast<double>(registry.storage<entt::entity>().in_use()) / 250.0, 0.0, 1.0);
        const double fixed_dt = context.fixed_dt();

    // Compiled NEAT runtimes are keyed by entity; drop those of dead entities so the cache (and the
    // state digest that walks it) does not grow with every death over a run.
    if (context.tick_count() % 600 == 0) {
        std::erase_if(neat_runtimes_, [&](const auto& entry) { return !registry.valid(entry.first.entity); });
    }

    affinity_set_.clear_keep_capacity();
    std::vector<PreparedNeuralModule> prepared_modules;
    // Most entities use a single module; reserve enough for the common cohort
    // up front so preparation never reallocates while walking the registry.
    prepared_modules.reserve(static_cast<std::size_t>(view.size_hint()));
    for (auto entity : view) {
        auto& brain = view.get<BrainComponent>(entity);
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        auto& metabolism = view.get<MetabolismComponent>(entity);
        const auto& kinematics = view.get<KinematicsComponent>(entity);
        const auto& transform = view.get<TransformComponent>(entity);
        auto& lifecycle = view.get<LifecycleComponent>(entity);
        auto* memory = registry.try_get<MemoryComponent>(entity);
        if (memory != nullptr) {
            memory->ticks_since_feed++;
        }

        const bool bucket_cadence_enabled = timing_.interval_ticks > 1;
        if (bucket_cadence_enabled) {
            if (!TemporalBucketer::entity_due(
                    entity, &handle, context.tick_count(), timing_.interval_ticks, timing_.bucket_salt)) {
                if (decisions.try_get(entity) == nullptr) {
                    decisions.get_or_create(entity);
                }
                continue;
            }
        } else {
            brain.accumulator += fixed_dt;
            if (brain.update_interval <= 0.0) {
                brain.update_interval = fixed_dt;
            }
            if (brain.accumulator + 1e-9 < brain.update_interval) {
                if (decisions.try_get(entity) == nullptr) {
                    decisions.get_or_create(entity);
                }
                continue;
            }
        }

        const auto* genome = storage_.get(handle.id);
        if (genome == nullptr) {
            spdlog::warn("BrainInferenceSystem: missing genome id {}", handle.id);
            continue;
        }

        // Compact 41/8 bilateral AffinityBrains are batched: queued here in view order, then
        // gathered and stepped in parallel and committed in the same order by step_affinity_cohort.
        if (brain.kind == BrainComponent::Kind::Affinity && genome->affinity() != nullptr) {
            const float dt_brain = static_cast<float>(
                bucket_cadence_enabled
                    ? (fixed_dt * static_cast<double>(timing_.interval_ticks))
                    : (brain.update_interval > 0.0 ? brain.update_interval : fixed_dt));
            affinity_set_.push(entity, fetch_affinity_compiled(handle.id, *genome->affinity()), dt_brain);
            static_cast<void>(registry.get_or_emplace<AffinityBrainStateComponent>(entity));
            static_cast<void>(registry.get_or_emplace<SignalEmissionComponent>(entity));
            // The courtship output lives here; reproduction reads it for every diet.
            static_cast<void>(registry.get_or_emplace<BrainOptionStateComponent>(entity));
            decisions.get_or_create(entity);
            brain.accumulator = bucket_cadence_enabled ? 0.0 : std::fmod(brain.accumulator, brain.update_interval);
            continue;
        }

        step_legacy_brain(context, LegacyBrainStep{
            .entity = entity,
            .brain = brain,
            .handle = handle,
            .metabolism = metabolism,
            .kinematics = kinematics,
            .transform = transform,
            .lifecycle = lifecycle,
            .memory = memory,
            .genome = genome,
            .bucket_cadence_enabled = bucket_cadence_enabled,
            .terrain = terrain,
            .soil = soil,
            .global_density = global_density,
            .prepared_modules = prepared_modules,
            .neural_ms = neural_ms,
            .output_ms = output_ms,
            .telemetry_ms = telemetry_ms,
        });
    }
    step_affinity_cohort(context, neural_ms, output_ms);
    // The residual includes view setup, skipped entities, sensor preparation,
    // cadence bookkeeping and timer overhead; these phases never overlap.
    const double total_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - timing_begin).count();
    auto& timings = context.telemetry();
    timings.record_subphase_timing(FramePhase::Decide, "brain.input_and_cadence",
        std::max(0.0, total_ms - neural_ms - output_ms - telemetry_ms));
    timings.record_subphase_timing(FramePhase::Decide, "brain.neural_evaluation", neural_ms);
    timings.record_subphase_timing(FramePhase::Decide, "brain.output_and_commit", output_ms);
    timings.record_subphase_timing(FramePhase::Decide, "brain.telemetry_emit", telemetry_ms);
}

}  // namespace evolution::sim
