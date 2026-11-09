#pragma once

#include <cstdint>
#include <cstddef>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

class TemporalBucketer {
public:
    static std::uint32_t stable_hash(std::uint64_t value) noexcept {
        value ^= value >> 33U;
        value *= 0xff51afd7ed558ccdULL;
        value ^= value >> 33U;
        value *= 0xc4ceb9fe1a85ec53ULL;
        value ^= value >> 33U;
        return static_cast<std::uint32_t>(value ^ (value >> 32U));
    }

    static std::uint32_t bucket_for_entity(entt::entity entity,
                                           const GenomeHandleComponent* genome,
                                           std::uint32_t bucket_count,
                                           std::uint32_t salt) noexcept {
        if (bucket_count <= 1) {
            return 0;
        }
        const std::uint64_t base =
            genome != nullptr ? static_cast<std::uint64_t>(genome->id)
                              : static_cast<std::uint64_t>(entt::to_integral(entity));
        const std::uint64_t salted = base ^ (static_cast<std::uint64_t>(salt) << 32U) ^ salt;
        return stable_hash(salted) % bucket_count;
    }

    static bool entity_due(entt::entity entity,
                           const GenomeHandleComponent* genome,
                           std::size_t tick,
                           std::uint32_t interval_ticks,
                           std::uint32_t salt) noexcept {
        if (interval_ticks <= 1) {
            return true;
        }
        return bucket_for_entity(entity, genome, interval_ticks, salt) ==
               static_cast<std::uint32_t>(tick % interval_ticks);
    }
};

}  // namespace evolution::sim
