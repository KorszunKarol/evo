#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/sim/scent_sensing.h"

namespace evolution::sim {

/// Due AffinityBrain entities of one tick, in registry view order. The serial pre-pass fills
/// `entity`, `compiled` and `dt`; parallel workers own slot i of `state`, `inputs` and `outputs`;
/// the serial scatter commits the slots back in order. Capacity is kept across ticks.
struct AffinityWorkingSet {
    std::vector<entt::entity> entity;
    std::vector<const genetics::CompiledAffinityBrain*> compiled;
    std::vector<float> dt;
    std::vector<genetics::AffinityBrainState> state;
    std::vector<std::array<float, kBilateralInputCount>> inputs;
    std::vector<std::array<float, kBilateralOutputCount>> outputs;
    std::vector<std::uint8_t> admitted;
    /// Fold-change air backgrounds, sized and used only with EVOL_FOLD_CHANGE_SCENT.
    std::vector<AirOlfactionBackgroundComponent> olfaction;

    [[nodiscard]] std::size_t size() const noexcept { return entity.size(); }

    void clear_keep_capacity() noexcept {
        entity.clear();
        compiled.clear();
        dt.clear();
    }

    void push(entt::entity e, const genetics::CompiledAffinityBrain& brain, float step_dt) {
        entity.push_back(e);
        compiled.push_back(&brain);
        dt.push_back(step_dt);
    }

    /// Size the worker-owned slots to the cohort before the parallel phase.
    void size_slots() {
        state.resize(entity.size());
        inputs.resize(entity.size());
        outputs.resize(entity.size());
    }
};

}  // namespace evolution::sim
