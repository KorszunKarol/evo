/**
 * @file body_plan_genes.h
 * @brief Flat body-plan gene record, kept apart from body_plan.h so narrow component
 *        headers can store a plan without pulling in the genome schema.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace evolution::genetics {

inline constexpr std::size_t kMaxBodySegments = 8;

struct SegmentGenes {
    float length{0.25f};
    float girth{0.28f};
    bool legs{true};
    float leg_length{0.35f};
    float leg_thickness{0.06f};
};

/// Flat, fixed-size copy of BodyPlan used by development and mutation.
struct BodyPlanGenes {
    std::array<SegmentGenes, kMaxBodySegments> segments{};
    std::uint8_t segment_count{2};
    float neck_length{0.15f};
    float tail_length{0.15f};
    float armour{0.1f};
    float mouth{0.5f};
};

}  // namespace evolution::genetics
