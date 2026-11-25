#pragma once

#include <entt/entity/entity.hpp>

#include "evolution/sim/perception/raw_optics.h"

namespace evolution::sim {

struct RawOpticsComponent {
    OpticalGenomeV1 genome{};
    std::uint64_t ticket_seed{0};
    std::array<OpticalRgb, kMaxOpticalRays> retina{};
    std::uint32_t previous_ray_count{0};
    BilateralOpticalPorts pools{};
    bool plant_touch{false};
    bool animal_touch{false};
    MateChoiceOpticsV1 courtship{};
    entt::entity partner{entt::null};
    std::uint64_t last_presentation_frame{0};
    ContactOutcomeMemoryV1 mouth{};
    std::uint8_t gland_charge{0};
};

}  // namespace evolution::sim
