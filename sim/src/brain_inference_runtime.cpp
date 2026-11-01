#include "evolution/sim/brain_inference_system.h"

#include <algorithm>
#include <tuple>

namespace evolution::sim {

BrainInferenceSystem::BrainInferenceSystem(genetics::GenomeStorage& storage,
                                           Timing timing,
                                           bool egocentric_locomotion_outputs) noexcept
    : storage_(storage),
      egocentric_locomotion_outputs_(egocentric_locomotion_outputs),
      timing_(timing) {}


StateDigestCoverage BrainInferenceSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [storage, egocentric, timing, runtimes, input, output,
                 context, gating, module_buffer, module_weights] = *this;
    const auto& [interval, salt, max_age] = timing;
    digest.fields(egocentric,
                  interval, salt, max_age);
    std::vector<NeatRuntimeKey> keys;
    keys.reserve(runtimes.size());
    for (const auto& [key, runtime] : runtimes) keys.push_back(key);
    std::sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) {
        return std::tie(a.entity, a.genome_id, a.module_index) <
               std::tie(b.entity, b.genome_id, b.module_index);
    });
    digest.add(keys.size());
    for (const auto& key : keys) {
        const auto& [entity, genome, module] = key;
        digest.fields(entity, genome, module);
        runtimes.at(key).append_state_digest(digest);
    }
    // Genome storage is checkpointed separately. Evaluation working buffers are
    // initialized before consumption and carry no recurrent state.
    return StateDigestCoverage::Covered;
}


std::span<double> BrainInferenceSystem::ensure_output_buffer(std::size_t count) {
    output_buffer_.resize(count);
    return std::span<double>(output_buffer_);
}

std::size_t BrainInferenceSystem::NeatRuntimeKeyHash::operator()(const NeatRuntimeKey& key) const noexcept {
    std::size_t seed = static_cast<std::size_t>(static_cast<std::uint32_t>(key.entity));
    auto mix = [&seed](std::size_t value) noexcept {
        seed ^= value + 0x9E3779B97F4A7C15ULL + (seed << 6U) + (seed >> 2U);
    };
    mix(static_cast<std::size_t>(key.genome_id));
    mix(static_cast<std::size_t>(key.module_index));
    return seed;
}

genetics::BrainNeat& BrainInferenceSystem::fetch_neat_runtime(entt::entity entity,
                                                              genetics::GenomeId id,
                                                              std::uint32_t module_index,
                                                              const evolution::genome::NEAT& neat) {
    const NeatRuntimeKey key{
        .entity = entity,
        .genome_id = id,
        .module_index = module_index,
    };
    auto it = neat_runtimes_.find(key);
    if (it != neat_runtimes_.end()) {
        return it->second;
    }
    auto [inserted, ok] = neat_runtimes_.emplace(key, genetics::BrainNeat(neat));
    inserted->second.reset_state();
    return inserted->second;
}


}  // namespace evolution::sim
