/**
 * @file brain_inference_system.h
 * @brief Executes neural controllers and writes actuation intents.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "evolution/genetics/brain_affinity.h"
#include "evolution/genetics/brain_neat.h"
#include "evolution/genetics/brain_mlp.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/hot/brain_working_set.h"
#include "evolution/sim/scheduler.h"

namespace evolution::sim {

/**
 * @brief System responsible for running per-entity brain inference.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity Construction is O(1).
 * @note Maintains runtime caches for NEAT recurrent state.
 * @warning Requires deterministic scheduling before MotorSystem.
 * @threadsafe @notthreadsafe.
 */
class BrainInferenceSystem final : public ISystem {
public:
    struct Timing {
        std::uint32_t interval_ticks{1};
        std::uint32_t bucket_salt{0xB0A17U};
        double max_perception_age_s{0.25};
        bool affinity_curl{true};  ///< EVOL_BRAIN_CURL: compile AffinityBrains with the curl J.
    };

    /**
     * @brief Construct the system.
     * @param storage Genome source; must outlive the system.
     * @param timing Brain update cadence and perception staleness limit.
     * @threadsafe @notthreadsafe.
     */
    BrainInferenceSystem(genetics::GenomeStorage& storage, Timing timing) noexcept;

    /**
     * @brief Evaluate brains for entities whose update interval has elapsed.
     * @param context SimulationContext& Tick metadata and registry access.
     * @return None.
     * @throws None.
     * @complexity O(E × W) where E = active brains and W = weights/edges per brain.
     * @note Only entities with BrainComponent and ActuationComponent are processed.
     * @warning Must run on the simulation thread before motor integration.
     * @threadsafe @notthreadsafe.
     */
    void tick(SimulationContext& context) override;
    StateDigestCoverage append_state_digest(StateDigestBuilder& digest) const override;

    /**
     * @brief Retrieve the system identifier.
     * @param None.
     * @return std::string_view Literal name of the system.
     * @throws None.
     * @complexity O(1).
     * @note Used for diagnostics.
     * @warning None.
     * @threadsafe Thread-safe for concurrent reads.
     */
    [[nodiscard]] std::string_view name() const noexcept override { return name_; }

private:
    struct NeatRuntimeKey {
        entt::entity entity{entt::null};
        genetics::GenomeId genome_id{0};
        std::uint32_t module_index{0};

        [[nodiscard]] bool operator==(const NeatRuntimeKey& other) const noexcept = default;
    };

    struct NeatRuntimeKeyHash {
        [[nodiscard]] std::size_t operator()(const NeatRuntimeKey& key) const noexcept;
    };

    [[nodiscard]] std::span<double> ensure_output_buffer(std::size_t count);
    [[nodiscard]] genetics::BrainNeat& fetch_neat_runtime(entt::entity entity,
                                                          genetics::GenomeId id,
                                                          std::uint32_t module_index,
                                                          const evolution::genome::NEAT& neat);
    [[nodiscard]] const genetics::CompiledAffinityBrain& fetch_affinity_compiled(
        genetics::GenomeId id,
        const evolution::genome::AffinityBrain& brain);
    void step_affinity_cohort(SimulationContext& context, double& neural_ms, double& output_ms);
    struct LegacyBrainStep;  // sim/src/brain/legacy_brain_step.h
    void step_legacy_brain(SimulationContext& context, const LegacyBrainStep& step);

    static constexpr std::string_view name_ = "brain_inference";
    genetics::GenomeStorage& storage_;
    Timing timing_{};
    std::unordered_map<NeatRuntimeKey, genetics::BrainNeat, NeatRuntimeKeyHash> neat_runtimes_{};
    std::unordered_map<genetics::GenomeId, genetics::CompiledAffinityBrain> affinity_cache_{};
    AffinityWorkingSet affinity_set_{};
    std::vector<double> input_buffer_{};
    std::vector<double> output_buffer_{};
    std::vector<double> context_buffer_{};
    std::vector<double> gating_buffer_{};
    std::vector<double> module_buffer_{};
    std::vector<double> module_weight_buffer_{};
};

}  // namespace evolution::sim
