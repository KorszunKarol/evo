#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/reproduction.h"
#include "evolution/sim/scent_sensing.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/telemetry_system.h"
#include "evolution/sim/temporal_bucketer.h"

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
    auto& registry = context.registry();
    auto& decisions = context.decisions();
    auto view = registry.view<BrainComponent,
                              GenomeHandleComponent,
                              MetabolismComponent,
                              KinematicsComponent,
                              TransformComponent,
                              LifecycleComponent>();

    const double fixed_dt = context.fixed_dt();
    const bool bucket_cadence_enabled = timing_.interval_ticks > 1;
    affinity_set_.clear_keep_capacity();
    for (auto entity : view) {
        auto& brain = view.get<BrainComponent>(entity);
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        auto* memory = registry.try_get<MemoryComponent>(entity);
        if (memory != nullptr) {
            memory->ticks_since_feed++;
        }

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

        const auto* genome_brain = genome->affinity();
        if (genome_brain == nullptr) {
            continue;
        }

        const float dt_brain = static_cast<float>(
            bucket_cadence_enabled ? fixed_dt * static_cast<double>(timing_.interval_ticks)
                                   : brain.update_interval);
        affinity_set_.push(entity, fetch_affinity_compiled(handle.id, *genome_brain), dt_brain);
        static_cast<void>(registry.get_or_emplace<AffinityBrainStateComponent>(entity));
        static_cast<void>(registry.get_or_emplace<SignalEmissionComponent>(entity));
        decisions.get_or_create(entity);
        brain.accumulator = bucket_cadence_enabled ? 0.0 : std::fmod(brain.accumulator, brain.update_interval);
    }
    step_affinity_cohort(context, neural_ms, output_ms);
    // The residual includes view setup, skipped entities, sensor preparation,
    // cadence bookkeeping and timer overhead; these phases never overlap.
    const double total_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - timing_begin).count();
    auto& timings = context.telemetry();
    timings.record_subphase_timing(FramePhase::Decide, "brain.input_and_cadence",
        std::max(0.0, total_ms - neural_ms - output_ms));
    timings.record_subphase_timing(FramePhase::Decide, "brain.neural_evaluation", neural_ms);
    timings.record_subphase_timing(FramePhase::Decide, "brain.output_and_commit", output_ms);
}

}  // namespace evolution::sim
