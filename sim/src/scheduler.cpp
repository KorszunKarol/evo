#include "evolution/sim/scheduler.h"

#include <chrono>
#include <spdlog/spdlog.h>

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

namespace evolution::sim {

namespace {

[[nodiscard]] bool is_commit_stage(Scheduler::SystemStage stage) noexcept {
    return stage == Scheduler::SystemStage::CommitWorld ||
           stage == Scheduler::SystemStage::CommitEcology ||
           stage == Scheduler::SystemStage::CommitPopulationControl;
}

}  // namespace

void Scheduler::add_system(std::unique_ptr<ISystem> system) {
    add_system(SystemStage::ResolveEcology, std::move(system));
}

void Scheduler::add_system(SystemStage stage, std::unique_ptr<ISystem> system) {
    if (!system) {
        return;
    }
    const auto idx = static_cast<std::size_t>(stage);
    staged_systems_[idx].emplace_back(std::move(system));
}

void Scheduler::tick_systems(SimulationContext& context) {
    using Clock = std::chrono::high_resolution_clock;
    using Ms = std::chrono::duration<double, std::milli>;

    context.prepare_caches();
    context.decisions().mark_all_stale();

    for (std::size_t idx = 0; idx < staged_systems_.size(); ++idx) {
        const auto phase = static_cast<SystemStage>(idx);
        context.set_phase(phase);

        if (is_commit_stage(phase)) {
            context.commands().apply(context.registry());
        }

        for (const auto& system : staged_systems_[idx]) {
#ifdef TRACY_ENABLE
            ZoneScoped;
            ZoneText(system->name().data(), system->name().size());
#endif
            const auto t0 = Clock::now();
            system->tick(context);
            const auto t1 = Clock::now();
            const double ms = Ms(t1 - t0).count();
            context.telemetry().record_system_timing(phase, system->name(), ms);
            // Log abnormally slow systems for profiling; threshold avoids spam.
            if (ms > 5.0) {
                spdlog::warn("[SLOW SYSTEM] {} took {:.2f} ms", system->name(), ms);
            }
        }
    }

    context.commands().apply(context.registry());
}

}  // namespace evolution::sim
