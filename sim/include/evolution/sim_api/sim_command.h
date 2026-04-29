#pragma once

#include <cstdint>
#include <string>

#include "evolution/sim/components.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim_api {

enum class SimCommandType {
    SpawnPlant,
    SpawnCreature,
    KillEntity,
    AddEnergy,
    RemoveEnergy,
    ModifyTerrain,
    ModifySoil,
    SetClimateModifier,
    SetTimeScale,
    SelectEntity,
    TagEntity,
};

struct SimCommand {
    SimCommandType type{SimCommandType::SelectEntity};
    sim::EntityStableId target{0};
    sim::Vec3 world_position{};
    double amount{0.0};
    std::uint64_t seed{0};
    std::uint32_t species_id{0};
    std::string tag{};
};

}  // namespace evolution::sim_api
