#include "evolution/sim/brain_inference_system.h"

namespace evolution::sim {

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                           Timing timing) noexcept
    : storage_(storage), timing_(timing) {}


StateDigestCoverage BrainInferenceSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [interval, salt, max_age, affinity_curl] = timing_;
    digest.fields(interval, salt, max_age);
    if (!affinity_curl) digest.fields(affinity_curl);
    // Compiled brains derive from stored genomes. Recurrent state is digested in the ECS.
    return StateDigestCoverage::Covered;
}

const genetics::CompiledAffinityBrain& BrainInferenceSystem::fetch_affinity_compiled(
    genetics::GenomeId id,
    const evolution::genome::AffinityBrain& brain) {
    if (const auto it = affinity_cache_.find(id); it != affinity_cache_.end()) {
        return it->second;
    }
    auto [inserted, ok] = affinity_cache_.emplace(id, genetics::CompileAffinityBrain(brain, timing_.affinity_curl));
    return inserted->second;
}


}  // namespace evolution::sim
