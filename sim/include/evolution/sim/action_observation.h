#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

enum class DeathCause : std::uint8_t;

inline constexpr std::uint64_t kNoObservedTick = std::numeric_limits<std::uint64_t>::max();

/// Observation-only record of a creature's last committed actions, written where the
/// action is committed so snapshots and inspection can report it truthfully. No
/// simulation system reads it for decisions, so it is excluded from the state digest.
struct ActionObservationComponent {
    std::uint64_t last_feed_tick{kNoObservedTick};
    EntityStableId last_feed_target{0};  ///< plant or prey stable id
    std::uint64_t last_attack_tick{kNoObservedTick};
    EntityStableId last_attack_target{0};
};

/// One creature death, captured during settlement before the entity is destroyed.
struct DeathObservation {
    std::uint64_t tick{0};
    EntityStableId id{0};
    DeathCause cause{};
    DietType diet{DietType::Herbivore};
    Vec3 position{};
    float body_length{0.0F};
};

/// Fixed-capacity ring of recent deaths so a snapshot taken every N ticks can report
/// every death since the previous one. Observation-only; never read by the simulation.
class DeathObservationRing {
public:
    static constexpr std::size_t kCapacity = 4096;

    void record(const DeathObservation& death) noexcept {
        entries_[static_cast<std::size_t>(total_ % kCapacity)] = death;
        ++total_;
    }

    /// Appends, oldest first, every retained death with tick > after_tick. If more than
    /// kCapacity deaths happened since then, the oldest are lost; callers can detect
    /// that by comparing total_recorded() between extractions.
    void copy_after(std::uint64_t after_tick, std::vector<DeathObservation>& out) const {
        const std::uint64_t retained = total_ < kCapacity ? total_ : kCapacity;
        for (std::uint64_t i = total_ - retained; i < total_; ++i) {
            const DeathObservation& death = entries_[static_cast<std::size_t>(i % kCapacity)];
            if (death.tick > after_tick) {
                out.push_back(death);
            }
        }
    }

    [[nodiscard]] std::uint64_t total_recorded() const noexcept { return total_; }

private:
    std::array<DeathObservation, kCapacity> entries_{};
    std::uint64_t total_{0};
};

}  // namespace evolution::sim
