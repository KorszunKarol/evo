#pragma once

#include <algorithm>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"

namespace evolution::sim {

struct FeedingClaim {
    entt::entity source{entt::null};
    entt::entity target{entt::null};
    EntityStableId source_id{0};
    EntityStableId target_id{0};
    double amount{0.0};
};

struct FeedingClaimBuffer {
    std::vector<FeedingClaim> claims;

    void clear_keep_capacity() { claims.clear(); }

    void sort_deterministic() {
        std::stable_sort(claims.begin(), claims.end(), [](const FeedingClaim& a, const FeedingClaim& b) {
            if (a.target_id != b.target_id) {
                return a.target_id < b.target_id;
            }
            return a.source_id < b.source_id;
        });
    }
};

}  // namespace evolution::sim
