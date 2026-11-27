#pragma once

#include <algorithm>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components/core.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim {

struct SnapshotMetadata {
    bool valid{false};
    bool fresh_this_tick{false};
    std::size_t last_update_tick{0};
    double age_s{0.0};
};

struct DecisionSnapshot {
    SnapshotMetadata meta{};
    double impulse_x{0.0};
    double impulse_z{0.0};
    double turn{0.0};
    double throttle{0.0};
    double brake{0.0};
    double strafe{0.0};
    double desired_speed{0.0};
    bool jump{false};
    bool eat{false};
    bool attack{false};
    /// Brain's courtship output; persists until its next step. Gates pairing under courtship_action.
    bool courtship{false};
    ActionSource eat_source{ActionSource::None};
    ActionSource move_source{ActionSource::None};
    bool fresh_this_tick{false};
    bool valid{false};
    std::size_t last_update_tick{0};
    double age_s{0.0};
};

class DecisionBuffer {
public:
    void prepare(std::size_t registry_capacity) {
        if (entries_.size() < registry_capacity) {
            entries_.resize(registry_capacity);
            owners_.resize(registry_capacity, entt::null);
        }
    }

    DecisionSnapshot& get_or_create(entt::entity entity) {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) {
            entries_.resize(idx + 1);
            owners_.resize(idx + 1, entt::null);
        }
        if (owners_[idx] != entity) {
            entries_[idx] = {};
            owners_[idx] = entity;
        }
        return entries_[idx];
    }

    const DecisionSnapshot* try_get(entt::entity entity) const {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size() || owners_[idx] != entity) return nullptr;
        return &entries_[idx];
    }

    DecisionSnapshot* try_get_mut(entt::entity entity) {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size() || owners_[idx] != entity) return nullptr;
        return &entries_[idx];
    }

    void mark_all_stale() {
        for (auto& decision : entries_) {
            decision.fresh_this_tick = false;
            decision.meta.fresh_this_tick = false;
        }
    }

    void begin_tick(std::size_t tick_count, double fixed_dt) noexcept {
        for (auto& decision : entries_) {
            decision.fresh_this_tick = false;
            decision.meta.fresh_this_tick = false;
            if (decision.valid || decision.meta.valid) {
                const auto last_tick = std::max(decision.last_update_tick, decision.meta.last_update_tick);
                decision.age_s = static_cast<double>(tick_count - last_tick) * fixed_dt;
                decision.meta.age_s = decision.age_s;
            }
        }
    }

    void clear() {
        entries_.clear();
        owners_.clear();
    }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

private:
    std::vector<DecisionSnapshot> entries_{};
    std::vector<entt::entity> owners_{};
};

struct RuntimeAiState {
    DecisionBuffer decisions{};
};

}  // namespace evolution::sim
