#pragma once

#include <cstdint>

#include <entt/entt.hpp>

#include "evolution/sim/components.h"

namespace evolution::sim {

// Frame-local immutable view used by feeding proposal generation. Dynamic
// resource fields are refreshed each feeding tick; no pointers are retained.
struct FoodRecord {
    EntityStableId stable_id{0};
    entt::entity entity{entt::null};
    Vec3 position{};
    float radius{0.0F};
    float energy{0.0F};
    float nitrogen{0.0F};
    std::uint16_t species_id{0};
    std::uint32_t spatial_cell{0};
    bool alive{false};
};

struct ConsumerRecord {
    EntityStableId stable_id{0};
    entt::entity entity{entt::null};
    Vec3 position{};
    float reach{0.0F};
    float capacity{0.0F};
    FeedingIntent intent{};
};

struct FeedingContact {
    EntityStableId consumer{0};
    EntityStableId resource{0};
    float distance{0.0F};
    float relative_speed{0.0F};
    float contact_duration{0.0F};
    float alignment{0.0F};
};

struct FeedingProposal {
    EntityStableId consumer{0};
    EntityStableId resource{0};
    float requested_amount{0.0F};
    float success_probability{0.0F};
    float distance_sq{0.0F};
    float competition_pressure{0.0F};
    float access{0.0F};
    float gross_gain{0.0F};
    float handling_cost{0.0F};
    float toxin_damage{0.0F};
    float thorn_damage{0.0F};
    float net_gain{0.0F};
    std::uint8_t species_id{0};
    std::uint32_t attempt_sequence{0};
    std::uint32_t food_record_index{UINT32_MAX};
};

struct FeedingOutcome {
    EntityStableId consumer{0};
    EntityStableId resource{0};
    float amount_harvested{0.0F};
    float net_gain{0.0F};
    float nitrogen_harvested{0.0F};
    float handling_cost{0.0F};
    float toxin_damage{0.0F};
    float thorn_damage{0.0F};
    bool success{false};
    std::uint32_t food_record_index{UINT32_MAX};
};

}  // namespace evolution::sim
