#pragma once

#include <cstdint>
#include <entt/entity/entity.hpp>
#include "evolution/genetics/genome_types.h"
#include "evolution/sim/components/core.h"

namespace evolution::sim {

/**
 * @brief Deterministic fitness metrics accumulated per entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1) storage and update per tick.
 * @note Age integrates simulation time while energy integral accumulates using the current tick's metabolic energy.
 * @warning Ensure systems update this component exactly once per tick to preserve determinism.
 * @threadsafe @notthreadsafe Updates occur on the simulation thread without external synchronization.
 */
struct FitnessComponent {
    /// @brief Number of offspring spawned via reproduction systems.
    std::uint32_t offspring_count{0};
};

struct LineageComponent {
    LineageId lineage_id{0};
    LineageId founder_lineage{0};
    LineageId parent_lineage_a{0};
    LineageId parent_lineage_b{0};

    genetics::GenomeId genome_id{0};
    genetics::GenomeId parent_genome_a{0};
    genetics::GenomeId parent_genome_b{0};
    genetics::GenomeId founder_genome{0};

    std::uint32_t generation{0};
    double birth_time{0.0};
    bool asexual{false};
};

struct ParentageComponent {
    entt::entity parent_a{entt::null};
    entt::entity parent_b{entt::null};
    LineageId parent_lineage_a{0};
    LineageId parent_lineage_b{0};
    double birth_time{0.0};
    bool survival_credit_applied{false};
};

/**
 * @brief Reproduction policy and cooldown state for an entity.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity O(1).
 * @note Consumed by ReproductionSystem to gate mating opportunities.
 * @warning Timer must be advanced deterministically; keep updates within simulation thread.
 * @threadsafe @notthreadsafe.
 */
struct ReproductionComponent {
    /// @brief Minimum cooldown duration between reproduction attempts (seconds).
    double cooldown{5.0};
    /// @brief Time remaining before reproduction is allowed (seconds).
    double timer{0.0};
    /// @brief Number of offspring births successfully committed for this parent.
    std::uint64_t successful_birth_sequence{0};
    /// @brief Radius within which potential mates are considered (meters).
    double mate_radius{3.0};
    /// @brief Minimum energy required to initiate reproduction.
    double energy_threshold{120.0};
    /// @brief Multiplicative sensitivity to local density pressure.
    double density_sensitivity{0.8};
    /// @brief Ideal local creature count before reproduction is penalized.
    double ideal_local_density{6.0};
    /// @brief Radius in meters used for local density query.
    double density_query_radius{4.0};
    /// @brief Pressure threshold above which reproduction is fully blocked.
    double critical_density_pressure{3.0};
    /// @brief Minimum successful lifetime feeds required before reproduction can proceed.
    std::uint32_t min_successful_feeds{0};
    /// @brief Minimum recent successful feeds required before reproduction can proceed.
    std::uint32_t min_recent_successful_feeds{0};
    /// @brief Recency window for the recent feeding gate, in ticks. Zero disables recency.
    std::uint32_t successful_feed_window_ticks{0};
    /// Heritable seconds of full-effort spending kept back at breeding; negative: legacy rule.
    double reserve_horizon_s{-1.0};
};

/// Latest reproduction gate evaluation published by ReproductionSystem.
struct ReproductionReadinessComponent {
    std::uint64_t evaluation_tick{0};
    double required_energy{0.0};
    double available_energy{0.0};
    bool lifecycle_allowed{false};
    bool density_allowed{false};
    bool timer_ready{false};
    bool energy_ready{false};
    bool feeding_ready{false};
    /// Eligible to advertise as a courtship target; funding may still be in progress.
    bool mate_signal_ready{false};
    bool ready{false};
};

}  // namespace evolution::sim
