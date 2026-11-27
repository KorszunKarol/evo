#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include "evolution/sim/components/core.h"

namespace evolution::sim {

/// A FloraV3 seed packet in transit in a creature's gut (eaten with ripe or fallen fruit). The
/// packet is a FloraV3 ledger stock; at release_tick it is dropped where the carrier stands.
struct GutSeedPacket {
    std::uint64_t release_tick{0};
    std::uint64_t flora_packet_id{0};  ///< Native integer packet, owned by the flora ledger.
};

struct GutSeedComponent {
    static constexpr std::size_t kCapacity = 4;
    std::array<GutSeedPacket, kCapacity> packets{};
    std::uint8_t count{0};
    std::uint64_t browse_lock{0};  ///< FloraV3 plant or fallen-fruit handle the mouth is working on
    double browse_carry{0.0};      ///< oral service carried toward the next whole lot
};

/**
 * @brief Derived ecological capabilities used by trait-mediated resource access.
 *
 * @note These values are phenotype outputs, not rewarded behavior labels.
 */
struct EcologicalTraitComponent {
    double reach{1.0};
    double bite_force{1.0};
    double gut_efficiency{1.0};
    double detox_capacity{0.0};
    double armor{0.0};
    double water_mobility{0.0};
    double movement_efficiency{1.0};
    double sensory_acuity{1.0};
    double niche_width{1.0};
    double resource_specialization{0.0}; ///< -1 soft/grazer bias, +1 defended-resource bias.
    double danger_memory_sensitivity{1.0};
    double grazing_memory_avoidance{1.0};
    double corpse_nutrient_attraction{1.0};
    double traffic_following_bias{1.0};
    double memory_gradient_following{1.0};
    double exploration_when_memory_flat{1.0};
};

/**
 * @brief Heritable coefficients for interpreting patch ecology signals.
 *
 * @note These coefficients bias sensory weighting and strategy tendencies only;
 *       they do not directly grant fitness.
 */
struct PatchStrategyTraitsComponent {
    double patch_memory_sensitivity{1.0};
    double grazing_avoidance_bias{1.0};
    double corpse_bloom_attraction{1.0};
    double danger_avoidance_bias{1.0};
    double traffic_following_bias{1.0};
    double recovery_gradient_sensitivity{1.0};
    double resource_selectivity{1.0};
    double juvenile_resource_need{1.0};
    double offspring_investment_bias{1.0};
};

/**
 * @brief Passive ecological signature accumulated for observation and telemetry.
 *
 * @note Feeding and environment systems update this; fitness systems must not read it as a direct reward.
 */
struct EcologySignatureComponent {
    double grass_energy{0.0};
    double toxic_energy{0.0};
    double hard_plant_energy{0.0};
    double shoreline_energy{0.0};
    double aquatic_energy{0.0};
    double toxin_damage_taken{0.0};
    double thorn_damage_taken{0.0};
    double time_near_water{0.0};
    double time_drinking{0.0};
    double time_dehydrated{0.0};
    double time_in_drinkable_water{0.0};
    double time_by_biome[4]{};
    double local_competition_accum{0.0};
    double feeding_access_accum{0.0};
    std::uint32_t feeding_events{0};
};

struct FeedingExperienceComponent {
    static constexpr std::size_t kRecentSuccessfulFeedCapacity = 16;
    std::uint32_t successful_feeds{0};
    std::uint32_t brain_attributed_successful_feeds{0};
    std::array<std::uint64_t, kRecentSuccessfulFeedCapacity> recent_successful_feed_ticks{};
    std::array<std::uint64_t, kRecentSuccessfulFeedCapacity> recent_brain_successful_feed_ticks{};
    std::uint8_t recent_successful_feed_count{0};
    std::uint8_t recent_successful_feed_cursor{0};
    std::uint8_t recent_brain_successful_feed_count{0};
    std::uint8_t recent_brain_successful_feed_cursor{0};
    double successful_feed_energy_progress{0.0};
    double brain_successful_feed_energy_progress{0.0};

    void record_successful_feed(std::uint64_t tick, ActionSource eat_source = ActionSource::None) noexcept {
        if (successful_feeds < std::numeric_limits<std::uint32_t>::max()) {
            ++successful_feeds;
        }
        record_recent(recent_successful_feed_ticks,
                      recent_successful_feed_count,
                      recent_successful_feed_cursor,
                      tick,
                      1);
        if (eat_source == ActionSource::Brain) {
            if (brain_attributed_successful_feeds <
                std::numeric_limits<std::uint32_t>::max()) {
                ++brain_attributed_successful_feeds;
            }
            record_recent(recent_brain_successful_feed_ticks,
                          recent_brain_successful_feed_count,
                          recent_brain_successful_feed_cursor,
                          tick,
                          1);
        }
    }

    [[nodiscard]] std::uint32_t record_ingested_energy(
        double amount,
        double success_energy_quantum,
        std::uint64_t tick,
        ActionSource eat_source = ActionSource::None) noexcept {
        if (!std::isfinite(amount) || amount <= 0.0) {
            return 0;
        }
        const double quantum = std::max(1e-12, success_energy_quantum);
        successful_feed_energy_progress += amount;
        const auto total_successes = static_cast<std::uint32_t>(std::min(
            std::floor(successful_feed_energy_progress / quantum),
            static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
        successful_feed_energy_progress -=
            static_cast<double>(total_successes) * quantum;
        successful_feeds = saturating_add(successful_feeds, total_successes);
        record_recent(recent_successful_feed_ticks,
                      recent_successful_feed_count,
                      recent_successful_feed_cursor,
                      tick,
                      total_successes);

        if (eat_source == ActionSource::Brain) {
            brain_successful_feed_energy_progress += amount;
            const auto brain_successes = static_cast<std::uint32_t>(std::min(
                std::floor(brain_successful_feed_energy_progress / quantum),
                static_cast<double>(std::numeric_limits<std::uint32_t>::max())));
            brain_successful_feed_energy_progress -=
                static_cast<double>(brain_successes) * quantum;
            brain_attributed_successful_feeds =
                saturating_add(brain_attributed_successful_feeds, brain_successes);
            record_recent(recent_brain_successful_feed_ticks,
                          recent_brain_successful_feed_count,
                          recent_brain_successful_feed_cursor,
                          tick,
                          brain_successes);
        }
        return total_successes;
    }

    [[nodiscard]] std::uint32_t recent_successful_feeds(std::uint64_t current_tick,
                                                        std::uint32_t window_ticks) const noexcept {
        if (window_ticks == 0) {
            return successful_feeds;
        }
        std::uint32_t count = 0;
        for (std::uint8_t i = 0; i < recent_successful_feed_count; ++i) {
            const std::uint64_t tick = recent_successful_feed_ticks[i];
            if (current_tick >= tick && current_tick - tick <= window_ticks) {
                ++count;
            }
        }
        return count;
    }

    [[nodiscard]] std::uint32_t recent_brain_attributed_successful_feeds(
        std::uint64_t current_tick,
        std::uint32_t window_ticks) const noexcept {
        if (window_ticks == 0) {
            return brain_attributed_successful_feeds;
        }
        std::uint32_t count = 0;
        for (std::uint8_t i = 0; i < recent_brain_successful_feed_count; ++i) {
            const std::uint64_t tick = recent_brain_successful_feed_ticks[i];
            if (current_tick >= tick && current_tick - tick <= window_ticks) {
                ++count;
            }
        }
        return count;
    }

private:
    [[nodiscard]] static std::uint32_t saturating_add(
        std::uint32_t value, std::uint32_t increment) noexcept {
        const auto remaining = std::numeric_limits<std::uint32_t>::max() - value;
        return value + std::min(remaining, increment);
    }

    static void record_recent(
        std::array<std::uint64_t, kRecentSuccessfulFeedCapacity>& ticks,
        std::uint8_t& count,
        std::uint8_t& cursor,
        std::uint64_t tick,
        std::uint32_t successes) noexcept {
        if (successes == 0) {
            return;
        }
        if (successes >= ticks.size()) {
            ticks.fill(tick);
            count = static_cast<std::uint8_t>(ticks.size());
            cursor = static_cast<std::uint8_t>(
                (cursor + successes % ticks.size()) % ticks.size());
            return;
        }
        for (std::uint32_t i = 0; i < successes; ++i) {
            ticks[cursor] = tick;
            cursor = static_cast<std::uint8_t>((cursor + 1U) % ticks.size());
        }
        count = static_cast<std::uint8_t>(
            std::min<std::size_t>(ticks.size(), count + successes));
    }
};

struct EcologicalFitnessLedgerComponent {
    std::array<double, kMaxEcologyResourceBuckets> gross_resource_energy{};
    std::array<double, kMaxEcologyResourceBuckets> net_resource_energy{};
    std::array<double, kMaxEcologyResourceBuckets> resource_attempts{};

    double prey_energy_gained{0.0};
    double toxin_damage{0.0};
    double thorn_damage{0.0};
    double predation_damage_taken{0.0};
    double movement_cost{0.0};
    double starvation_time{0.0};
    double dehydration_time{0.0};
    double water_intake{0.0};

    double competition_integral{0.0};
    double access_integral{0.0};

    std::uint32_t matured_offspring{0};  ///< Offspring that reached maturity (MaturityTrackingSystem).
    std::uint32_t feeding_events{0};
    std::uint32_t drink_events{0};

    // Predation funnel, cumulative over the creature's life (FeedingSystem). Hunter side, in
    // seconds: a prey within engage distance, within attack reach, and reach + attack intent;
    // then hits and kills. A kill offers prey reserve x conversion; the predator retains what
    // fits its free capacity, the rest leaves with the prey's death settlement.
    double hunt_target_time{0.0};
    double hunt_reach_time{0.0};
    double hunt_intent_in_reach_time{0.0};
    std::uint32_t hunt_hits{0};
    std::uint32_t hunt_kills{0};
    double kill_energy_offered{0.0};
    double kill_energy_retained{0.0};
    // Prey side: hits taken (damage is predation_damage_taken).
    std::uint32_t hits_taken{0};
};

}  // namespace evolution::sim
