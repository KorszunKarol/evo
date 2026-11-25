/**
 * @file reproduction_system.h
 * @brief Preference-driven mate selection and reproduction system.
 */

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/genome_ops.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/genetics/trait_extraction.h"
#include "evolution/genetics/brain_mlp.h"
#include "evolution/sim/action_observation.h"
#include "evolution/sim/scheduler.h"
#include "evolution/sim/hot/creature_phase_queries.h"

namespace evolution::sim {

struct EvolutionTuning;
class DecisionBuffer;

/// Read-only breeding diagnostics that ReproductionSystem accumulates while its state log is on
/// (set_state_log_interval > 0); printed as "[repro-state]" by diagnostics::LogBreedStates.
/// The simulation never reads it.
struct BreedStateLog {
    /// Where an adult's breeding is held up this tick, first failing gate wins.
    enum State : std::size_t {
        kCooldown, kFeedGate, kUnfunded, kFundedNoMateInReach, kFundedMateInReach, kFundedBred,
        kStateCount
    };
    // [diet: 0 herbivore, 1 carnivore][State] adult seconds; juvenile seconds per diet.
    std::array<std::array<double, kStateCount>, 2> seconds{};
    std::array<double, 2> juvenile_s{};
    std::array<double, 2> unreachable_s{};  ///< unfunded while reserve + share exceeds capacity
    // [diet][DeathCause] deaths so far, read from the death ring.
    std::array<std::array<std::uint32_t, 8>, 2> deaths_by_cause{};
    // Carnivore position and lifetime prey-in-sight seconds at the previous breed log, by stable
    // id: net displacement over a window with no prey in sight tells searching from milling.
    struct SearchSample {
        Vec3 position{};
        double target_time{0.0};
    };
    std::unordered_map<std::uint64_t, SearchSample> search_samples{};
    std::uint64_t deaths_counted{0};
    std::vector<DeathObservation> death_buffer{};
};

/**
 * @brief System that handles sexual reproduction with preference-based mate selection.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity Construction is O(1).
 * @note Uses PreferenceNet when available, falls back to energy/cooldown rules.
 * @warning Requires GenomeStorage and deterministic RNG seeding.
 * @threadsafe @notthreadsafe.
 */
class ReproductionSystem final : public ISystem {
public:
    /**
     * @brief Construct reproduction system with genome storage and configuration.
     * @param storage Reference to genome storage (must outlive system).
     * @param config Reproduction configuration parameters.
     * @param global_seed Global seed for deterministic operations.
     * @return None.
     * @throws None.
     * @complexity O(1).
     * @note Storage must outlive system instance.
     * @warning Passing dangling storage reference results in undefined behaviour.
     * @threadsafe @notthreadsafe.
     */
    explicit ReproductionSystem(genetics::GenomeStorage& storage,
                                 const genetics::ReproConfig& config,
                                 std::uint64_t global_seed) noexcept;

    /**
     * @brief Process reproduction opportunities for eligible entities.
     * @param context Simulation context with registry and timing.
     * @return None.
     * @throws None.
     * @complexity O(N × M) where N = eligible entities, M = candidates in radius.
     * @note Only processes entities with ReproductionComponent and GenomeHandleComponent.
     * @warning Must run after MetabolismSystem to ensure energy thresholds accurate.
     * @threadsafe @notthreadsafe.
     */
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    /**
     * @brief Retrieve system identifier.
     * @param None.
     * @return std::string_view Literal name.
     * @throws None.
     * @complexity O(1).
     * @note Used for diagnostics.
     * @warning None.
     * @threadsafe Thread-safe for concurrent reads.
     */
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

    /**
     * @brief Enable or disable asexual fallback reproduction.
     * @param enabled Whether asexual reproduction is allowed when no mate found.
     * @return None.
     * @throws None.
     * @complexity O(1).
     * @note Default is false (sexual reproduction only).
     * @warning None.
     * @threadsafe @notthreadsafe.
     */
    void set_asexual_fallback(bool enabled) noexcept { asexual_fallback_ = enabled; }
    /// When false, a herbivore and a carnivore are never mate candidates for each other.
    void set_cross_diet_mating(bool enabled) noexcept { cross_diet_mating_ = enabled; }
    /// When true, an animal pairs only while its brain's courtship output (option 5) is on.
    void set_courtship_action(bool enabled) noexcept { courtship_action_ = enabled; }
    void set_freeze_evolution(bool enabled) noexcept { freeze_evolution_ = enabled; }
    void set_density_gate_enabled(bool enabled) noexcept { density_gate_enabled_ = enabled; }
    void set_min_successful_feeds(std::uint32_t count) noexcept { min_successful_feeds_ = count; }
    void set_recent_successful_feed_gate(std::uint32_t count, std::uint32_t window_ticks) noexcept {
        min_recent_successful_feeds_ = count;
        successful_feed_window_ticks_ = window_ticks;
    }
    void set_require_brain_attributed_feeds(bool enabled) noexcept {
        require_brain_attributed_feeds_ = enabled;
    }
    /// Seconds between "[repro-state]" log lines (cumulative adult time per breeding state and
    /// diet); 0 = off. Read-only diagnostics: never changes results.
    void set_state_log_interval(double seconds) noexcept {
        state_log_interval_s_ = seconds;
        next_state_log_s_ = seconds;
    }

private:
    struct CandidateMate {
        entt::entity entity{entt::null};
        double distance{0.0};
        double acceptance_prob{0.0};
    };

    enum class ReproductionAttemptResult {
        Failed,
        BlockedEnergy,
        Success,
    };

    [[nodiscard]] std::vector<CandidateMate> FindCandidates(
        entt::registry& registry,
        entt::entity seeker,
        const Vec3& seeker_pos,
        double radius,
        const CreatureSpatialIndex* creature_index,
        const DecisionBuffer& decisions,
        std::uint64_t current_tick) const;

    [[nodiscard]] double EvaluatePreference(
        const evolution::genome::Genome& evaluator_genome,
        const evolution::genome::Genome& candidate_genome) const noexcept;

    [[nodiscard]] ReproductionAttemptResult AttemptReproduction(
        SimulationContext& context,
        entt::entity parent_a,
        entt::entity parent_b,
        std::uint64_t seed,
        double sim_time) const;

    // Everything a sexual child's genome depends on. The child is a pure
    // function of these, so its energy estimate can be reused across ticks.
    struct ChildEnergyKey {
        genetics::GenomeId genome_a{0};
        genetics::GenomeId genome_b{0};
        std::uint64_t event_seed{0};
        bool operator==(const ChildEnergyKey&) const noexcept = default;
    };
    struct ChildEnergyKeyHash {
        std::size_t operator()(const ChildEnergyKey& key) const noexcept;
    };
    using ChildEnergyCache = std::unordered_map<ChildEnergyKey, double, ChildEnergyKeyHash>;

    [[nodiscard]] const double* FindCachedChildEnergy(const ChildEnergyKey& key) const;

    static constexpr std::string_view name_ = "reproduction";
    // Derived phase scratch, rebuilt before any neighborhood query.
    CreaturePhaseQueries creature_queries_;
    genetics::GenomeStorage& storage_;
    genetics::ReproConfig config_;
    std::uint64_t global_seed_;
    bool asexual_fallback_{false};
    bool cross_diet_mating_{true};
    bool courtship_action_{false};
    bool freeze_evolution_{false};
    bool density_gate_enabled_{true};
    std::uint32_t min_successful_feeds_{0};
    std::uint32_t min_recent_successful_feeds_{0};
    std::uint32_t successful_feed_window_ticks_{0};
    bool require_brain_attributed_feeds_{false};
    double state_log_interval_s_{0.0};
    double next_state_log_s_{0.0};
    BreedStateLog breed_log_{};
    std::vector<CandidateMate> candidate_buffer_{};
    mutable std::vector<double> preference_input_buffer_{};
    /// Mate preference is a pure function of the two genomes (ids hash content), evaluated for
    /// every nearby pair on every tick; memoized by (evaluator, candidate) id.
    struct GenomePairHash {
        std::size_t operator()(const std::pair<genetics::GenomeId, genetics::GenomeId>& k) const noexcept {
            return static_cast<std::size_t>(k.first * 0x9E3779B97F4A7C15ULL ^ (k.second + 0x632BE59BD9B4E019ULL));
        }
    };
    mutable std::unordered_map<std::pair<genetics::GenomeId, genetics::GenomeId>, double, GenomePairHash>
        preference_cache_{};
    mutable std::vector<double> preference_output_buffer_{};
    // Energy-blocked pairs retry every tick. Entries not looked up for a whole
    // tick age out, so the cache only holds pairs that are still retrying.
    mutable ChildEnergyCache child_energy_current_{};
    mutable ChildEnergyCache child_energy_previous_{};
    std::uint64_t child_cache_rotate_tick_{0};
};

}  // namespace evolution::sim
