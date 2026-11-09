#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "evolution/sim/components/core.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim_api {

enum class EntityKind {
    Unknown,
    Plant,
    Creature,
};

struct EntityInspection {
    sim::EntityStableId id{0};
    EntityKind kind{EntityKind::Unknown};
    sim::Vec3 position{};
    sim::Vec3 velocity{};
    double energy{0.0};
    double max_energy{0.0};
    double health{0.0};
    double max_health{0.0};
    double age{0.0};
    std::uint64_t genome_id{0};
    std::uint32_t species_id{0};
    std::uint64_t lineage_id{0};
    sim::DietType diet{sim::DietType::Herbivore};
    std::string name{};
};

struct PickRay {
    sim::Vec3 origin{};
    sim::Vec3 direction{0.0, -1.0, 0.0};
    double max_distance{1'000.0};
};

struct QueryShape {
    sim::Vec3 center{};
    double radius{10.0};
};

struct QueryFilter {
    bool include_plants{true};
    bool include_creatures{true};
};

}  // namespace evolution::sim_api
