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

struct RaySight {
    entt::entity prey{entt::null};      ///< nearest seen herbivore
    entt::entity predator{entt::null};  ///< nearest seen carnivore
    Vec3 predator_direction{0.0, 0.0, 0.0};  ///< unit vector toward it, planar
    [[nodiscard]] bool empty() const noexcept { return prey == entt::null && predator == entt::null; }
};

/// Canopy cover c = 1 - exp(-sum LAI) of 8 m patches (EVOL_CANOPY_STEALTH): under the animal and
/// the most covered patch each hemifield's rays reach within one cell. Zero when the switch is off.
struct CoverSense {
    float under{0.0f};
    float left{0.0f};
    float right{0.0f};
    [[nodiscard]] bool empty() const noexcept { return under == 0.0f && left == 0.0f && right == 0.0f; }
};

struct PerceptionSnapshot {
    SnapshotMetadata meta{};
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
    double pursuit_proximity{0.0};
    double pursuit_bearing{0.0};
    // Aggregate perceptual features (computed from vision)
    double nearest_plant_bearing_rel{0.0};  // -1..1, relative to heading
    double nearest_plant_dist_norm{1.0};    // 0..1
    double plant_ray_fraction{0.0};         // 0..1
    double nearest_prey_bearing_rel{0.0};   // -1..1
    double nearest_prey_dist_norm{1.0};     // 0..1
    double prey_ray_fraction{0.0};          // 0..1
    double nearest_ready_mate_bearing_rel{0.0}; // -1..1, previous-tick courtship cue
    double nearest_ready_mate_dist_norm{1.0};   // 0..1; 1 means no signal-ready mate
    double distant_food_bearing_rel{0.0};       // -1..1, local payoff or coarse biomass gradient
    double distant_food_dist_norm{1.0};         // 0..1 confidence inverse; 1 means no food signal
    double nearest_easy_food_dist_norm{1.0};
    double nearest_easy_food_bearing_rel{0.0};
    double nearest_high_energy_food_dist_norm{1.0};
    double nearest_high_energy_food_bearing_rel{0.0};
    double nearest_toxic_food_dist_norm{1.0};
    double nearest_toxic_food_bearing_rel{0.0};
    double local_food_toxicity_mean{0.0};
    double local_food_hardness_mean{0.0};
    double local_food_energy_mean{0.0};
    double local_competition_pressure{0.0};
    double food_payoff_bearing_rel{0.0};
    double food_payoff_strength{0.0};
    double nearest_positive_food_dist_norm{1.0};
    double positive_food_confidence{0.0};
    double reachable_food_bearing_rel{0.0};
    double reachable_food_strength{0.0};
    double reachable_food_dist_norm{1.0};
    double reachable_food_confidence{0.0};
    double memory_local_traffic{0.0};
    double memory_local_grazing{0.0};
    double memory_local_danger{0.0};
    double memory_local_corpse_nutrients{0.0};
    double memory_grazing_contrast{0.0};
    double memory_danger_contrast{0.0};
    double memory_corpse_nutrients_contrast{0.0};
    double memory_danger_gradient_magnitude{0.0};
    double memory_corpse_nutrients_gradient_magnitude{0.0};
    double memory_nearest_grazing_bearing_rel{0.0};
    double memory_nearest_grazing_dist_norm{1.0};
    double memory_nearest_danger_bearing_rel{0.0};
    double memory_nearest_danger_dist_norm{1.0};
    double memory_nearest_corpse_bearing_rel{0.0};
    double memory_nearest_corpse_dist_norm{1.0};
    double local_water_zone_norm{0.0};
    double local_water_depth_norm{0.0};
    double shore_distance_norm{1.0};
    double water_availability_norm{0.0};
    double nearest_drinkable_water_bearing_rel{0.0};
    double nearest_drinkable_water_dist_norm{1.0};
    double nearest_drinkable_water_confidence{0.0};
    double nearest_shoreline_bearing_rel{0.0};
    double nearest_shoreline_dist_norm{1.0};
    double water_gradient_bearing_rel{0.0};
    double water_gradient_magnitude{0.0};
    double terrain_slope_bearing_rel{0.0};
    double terrain_slope_magnitude{0.0};
    /// Ray sense (EVOL_RAY_PREY_SENSE): nearest creatures inside this animal's own field of view
    /// and range. Empty when the switch is off. sight and cover stay the last members (the digest
    /// appends them only when set).
    RaySight sight{};
    CoverSense cover{};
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

class PerceptionCache {
public:
    void prepare(std::size_t registry_capacity) {
        if (entries_.size() < registry_capacity) {
            entries_.resize(registry_capacity);
            owners_.resize(registry_capacity, entt::null);
        }
    }

    PerceptionSnapshot& get_or_create(entt::entity entity) {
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

    const PerceptionSnapshot* try_get(entt::entity entity) const {
        const auto idx = entt::to_entity(entity);
        if (idx >= entries_.size() || owners_[idx] != entity) return nullptr;
        return &entries_[idx];
    }

    void clear() {
        entries_.clear();
        owners_.clear();
    }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

    void begin_tick(std::size_t tick_count, double fixed_dt) noexcept {
        for (auto& perception : entries_) {
            perception.meta.fresh_this_tick = false;
            if (perception.meta.valid) {
                perception.meta.age_s =
                    static_cast<double>(tick_count - perception.meta.last_update_tick) * fixed_dt;
            }
        }
    }

private:
    std::vector<PerceptionSnapshot> entries_{};
    std::vector<entt::entity> owners_{};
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
    PerceptionCache perception{};
    DecisionBuffer decisions{};
};

}  // namespace evolution::sim
