#pragma once

#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>

#include "evolution/sim/components.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim {

struct PerceptionSnapshot {
    Vec3 heading_forward{1.0, 0.0, 0.0};
    std::array<VisionRaySample, 64> vision_rays{};
    std::array<double, 64 * 3> vision_buffer{};
    std::uint32_t active_ray_count{0};
    double contact_count_norm{0.0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_norm{0.0};
    bool threat_present{false};
    Vec3 threat_direction{0.0, 0.0, 0.0};
    entt::entity pursuit_target{entt::null};
    double pursuit_distance_norm{0.0};
    double pursuit_bearing{0.0};
    // Aggregate perceptual features (computed from vision)
    double nearest_plant_bearing_rel{0.0};  // -1..1, relative to heading
    double nearest_plant_dist_norm{1.0};    // 0..1
    double plant_ray_fraction{0.0};         // 0..1
    double nearest_prey_bearing_rel{0.0};   // -1..1
    double nearest_prey_dist_norm{1.0};     // 0..1
    double prey_ray_fraction{0.0};          // 0..1
};

struct DecisionSnapshot {
    double impulse_x{0.0};
    double impulse_z{0.0};
    bool jump{false};
    bool eat{false};
    bool attack{false};
    bool fresh_this_tick{false};
};

class PerceptionCache {
public:
    void prepare(std::size_t registry_capacity) {
        if (entries_.size() < registry_capacity) {
            entries_.resize(registry_capacity);
        }
    }

    PerceptionSnapshot& get_or_create(entt::entity entity) {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) {
            entries_.resize(idx + 1);
        }
        return entries_[idx];
    }

    const PerceptionSnapshot* try_get(entt::entity entity) const {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) return nullptr;
        return &entries_[idx];
    }

    void clear() { entries_.clear(); }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

private:
    std::vector<PerceptionSnapshot> entries_{};
};

class DecisionBuffer {
public:
    void prepare(std::size_t registry_capacity) {
        if (entries_.size() < registry_capacity) {
            entries_.resize(registry_capacity);
        }
    }

    DecisionSnapshot& get_or_create(entt::entity entity) {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) {
            entries_.resize(idx + 1);
        }
        return entries_[idx];
    }

    const DecisionSnapshot* try_get(entt::entity entity) const {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) return nullptr;
        return &entries_[idx];
    }

    DecisionSnapshot* try_get_mut(entt::entity entity) {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size()) return nullptr;
        return &entries_[idx];
    }

    void mark_all_stale() {
        for (auto& decision : entries_) {
            decision.fresh_this_tick = false;
        }
    }

    void clear() { entries_.clear(); }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

private:
    std::vector<DecisionSnapshot> entries_{};
};

}  // namespace evolution::sim
