#pragma once

#include <cstdint>

#include <entt/entt.hpp>

namespace evolution::sim {

class SimulationContext;
enum class DeathCause : std::uint8_t;

enum class CreatureDeathDisposition : std::uint8_t {
    BiologicalCorpse,
    PopulationCullExport,
};

void defer_creature_death_settlement(
    SimulationContext& context,
    entt::entity entity,
    DeathCause cause,
    CreatureDeathDisposition disposition = CreatureDeathDisposition::BiologicalCorpse);

}  // namespace evolution::sim
