#include "evolution/sim/motor_system.h"
#include "evolution/sim/digestion_system.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/species_index_system.h"

#include <algorithm>
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/environment/feeding_system.h"

namespace evolution::sim {
StateDigestCoverage DigestionSystem::append_state_digest(StateDigestBuilder&) const {
    // No private state: digestion persists in ECS and world resource owners.
    return StateDigestCoverage::Covered;
}

StateDigestCoverage EnergyAccountingSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [max_closure_error, pass] = *this;
    (void)max_closure_error;  // log-only audit statistic
    digest.add(pass);
    return StateDigestCoverage::Covered;
}

namespace {
void append_reproduction_config(StateDigestBuilder& digest, const genetics::ReproConfig& config) {
    const auto& [structure, parameter, sigma, rate_scale, sigma_scale,
                 excess, disjoint, weight, body, immune_bits, immune_investment,
                 immune_sigma, reserve_sd, affinity_curl, affinity_distance_mode] = config;
    digest.fields(structure, parameter, sigma, rate_scale, sigma_scale,
                  excess, disjoint, weight, body);
    // The appended disease mutation controls are absent from legacy behavior.
    // Keep the off/default fingerprint byte-for-byte compatible; hash them only
    // when a caller deliberately changes one of the new controls.
    if (immune_bits != 0.0001 || immune_investment != 0.2 || immune_sigma != 0.02) {
        digest.fields(immune_bits, immune_investment, immune_sigma);
    }
    if (reserve_sd != 0.0) digest.fields(reserve_sd);
    if (!affinity_curl) digest.fields(affinity_curl);
    if (affinity_distance_mode != genetics::AffinityDistanceMode::Expressed) {
        digest.add(static_cast<std::uint64_t>(affinity_distance_mode));
    }
}
}

StateDigestCoverage ReproductionSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [queries, storage, config, seed, asexual, cross_diet, courtship, freeze, density, feeds,
                 recent_feeds, window, brain_feeds, state_log_interval, next_state_log,
                 breed_state_s, juvenile_s, unreachable_s, deaths_by_cause, search_samples, deaths_counted, death_buffer, candidates, inputs, preference_cache, outputs,
                 child_energy_current, child_energy_previous, child_cache_rotate_tick] = *this;
    // Breeding-state diagnostics only feed a log line; they never change outcomes.
    (void)state_log_interval;
    (void)next_state_log;
    (void)breed_state_s;
    (void)juvenile_s;
    (void)unreachable_s;
    (void)deaths_by_cause;
    (void)search_samples;
    (void)deaths_counted;
    (void)death_buffer;
    // Query scratch is rebuilt before use; it carries no authoritative state.
    (void)queries;
    // Child energy entries memoize a pure function of their keys; a restore
    // without them recomputes identical values, so outcomes cannot differ.
    (void)child_energy_current;
    (void)child_energy_previous;
    (void)child_cache_rotate_tick;
    // Mate preferences memoize a pure function of two genome ids, like the child energy cache.
    (void)preference_cache;
    // Genome storage is checkpointed by its owner. Preference buffers are fully
    // overwritten before evaluation; candidate_buffer_ is unused.
    (void)storage;
    (void)candidates;
    (void)inputs;
    (void)outputs;
    append_reproduction_config(digest, config);
    digest.fields(seed, asexual, freeze, density, feeds, recent_feeds, window, brain_feeds);
    // Appended experiment switch: the default keeps the fingerprint byte-compatible.
    if (!cross_diet) {
        digest.fields(cross_diet);
    }
    if (courtship) {
        digest.fields(courtship);
    }
    return StateDigestCoverage::Covered;
}

StateDigestCoverage SpeciesIndexSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [storage, config, target, threshold, interval, elapsed, verbose,
                 budget, count, species, genomes, pending, representatives,
                 next_id, cursor, rebuilding, seen_live, signatures] = *this;
    (void)storage; // Separately checkpointed; never hash its address.
    (void)verbose;
    (void)signatures;  // Pure function of stored genomes.
    append_reproduction_config(digest, config);
    digest.fields(target, threshold, interval, elapsed, budget, count,
                  genomes, next_id, cursor, rebuilding, seen_live);
    // Retain the full clustering continuation, including published labels.
    for (const auto* map : {&species, &pending}) {
        std::vector<genetics::GenomeId> keys;
        keys.reserve(map->size());
        for (const auto& [key, value] : *map) keys.push_back(key);
        std::sort(keys.begin(), keys.end());
        digest.add(static_cast<std::uint64_t>(keys.size()));
        for (const auto key : keys) digest.fields(key, map->at(key));
    }
    digest.add(static_cast<std::uint64_t>(representatives.size()));
    for (const auto& [genome, species_id] : representatives) digest.fields(genome, species_id);
    return StateDigestCoverage::Covered;
}


StateDigestCoverage VisionSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [timing] = *this;
    const auto& [interval, salt, age, parallel_min, grain] = timing;
    // Dispatch thresholds affect work placement only, not scientific state.
    (void)parallel_min;
    (void)grain;
    digest.fields(interval, salt, age);
    return StateDigestCoverage::Covered;
}

StateDigestCoverage FeedingSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [queries, scratch, tuning, debug, debug_interval, debug_elapsed] = *this;
    // Query values are refreshed each tick. Cached plant rows are validated
    // against exact topology and query bounds; cache history is not authoritative.
    (void)queries;
    (void)scratch;
    const auto& [tuning_debug, tuning_interval, damage, conversion, pursuit, engage, cooldown,
                 carnivore_prey, ray_sense, juvenile_prey] = tuning;
    // Debug output and its reporting clock never drive feeding decisions.
    (void)debug;
    (void)debug_interval;
    (void)debug_elapsed;
    (void)tuning_debug;
    (void)tuning_interval;
    digest.fields(damage, conversion, pursuit, engage, cooldown);
    // Appended experiment switch: the default keeps the fingerprint byte-compatible.
    if (carnivore_prey) {
        digest.fields(carnivore_prey);
    }
    if (ray_sense || juvenile_prey) {
        digest.fields(ray_sense, juvenile_prey);
    }
    return StateDigestCoverage::Covered;
}

// Keep diagnostic template instantiation out of the motor kernel translation
// unit: it can change GCC's contraction choices in otherwise unchanged math.
StateDigestCoverage MotorSystem::append_state_digest(StateDigestBuilder& digest) const {
    const auto& [jump, pursuit] = *this;
    digest.fields(jump, pursuit);
    return StateDigestCoverage::Covered;
}

}  // namespace evolution::sim
