/**
 * @file brain_inference_system.h
 * @brief Executes neural controllers and writes actuation intents.
 */

#pragma once

#include <cstdint>
#include <string_view>
#include <unordered_map>

#include "evolution/genetics/brain_affinity.h"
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
 * @note Caches compiled AffinityBrain networks by genome ID.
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
    [[nodiscard]] const genetics::CompiledAffinityBrain& fetch_affinity_compiled(
        genetics::GenomeId id,
        const evolution::genome::AffinityBrain& brain);
    void step_affinity_cohort(SimulationContext& context, double& neural_ms, double& output_ms);

    static constexpr std::string_view name_ = "brain_inference";
    genetics::GenomeStorage& storage_;
    Timing timing_{};
    std::unordered_map<genetics::GenomeId, genetics::CompiledAffinityBrain> affinity_cache_{};
    AffinityWorkingSet affinity_set_{};
};

}  // namespace evolution::sim
