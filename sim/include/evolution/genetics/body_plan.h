/**
 * @file body_plan.h
 * @brief Evolvable body plan: genes, development and physical consequences.
 *
 * See documentation/simulation/body_plan.md. Everything here is pure and
 * deterministic; development runs once per phenotype build, never per tick.
 */

#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "evolution/genetics/rng.h"
#include "genome_generated.h"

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

/// Phenotype developed from a body plan. Lengths in world metres, mass in kg.
struct DerivedMorphology {
    double length{0.0};        ///< full envelope along heading, incl. neck/head/tail
    double height{0.0};        ///< foot plane to top of envelope
    double width{0.0};         ///< lateral envelope incl. leg splay
    double trunk_length{0.0};
    double max_girth{0.0};
    double mass{1.0};
    std::uint8_t segment_count{1};
    std::uint8_t leg_pairs{0};
    double hip_height{0.0};
    double mean_leg_thickness{0.0};
    double com_height{0.0};
    double support_half_width{0.0};
    double swim_form{0.0};     ///< 0..1 elongation/tail/leglessness swim shape
    double neck_length{0.0};
    double tail_length{0.0};
    double armour{0.0};
    double mouth{0.5};
};

/// Physical and ecological parameters a body plan implies.
struct MorphologyConsequences {
    double max_speed{8.5};
    double acceleration{24.0};
    double turn_rate{2.8};
    double traction{1.0};
    double slope_penalty{0.4};
    double aquatic_mobility{0.4};
    double wading_depth{0.2};
    double transport_cost_scale{1.0};   ///< energy per metre relative to the reference body
    double structural_basal_scale{1.0}; ///< maintenance for legs, segments, armour, mouth
    double feeding_reach{1.5};
    double feeding_rate_scale{1.0};
    double attack_power_scale{1.0};
    double damage_taken_scale{1.0};
};

[[nodiscard]] BodyPlanGenes ReferenceBodyPlan() noexcept;

/// Plan implied by a legacy primitive body (shape + size), used when a genome has no plan.
[[nodiscard]] BodyPlanGenes LegacyBodyPlan(evolution::genome::ShapeType shape, float x, float y, float z) noexcept;

[[nodiscard]] BodyPlanGenes PlanGenes(const evolution::genome::Body& body) noexcept;
[[nodiscard]] BodyPlanGenes PlanGenes(const evolution::genome::BodyT& body) noexcept;
[[nodiscard]] std::unique_ptr<evolution::genome::BodyPlanT> MakeBodyPlanT(const BodyPlanGenes& genes);

/// Clamps every gene into its valid range and the segment count into 1..8.
void SanitizeBodyPlan(BodyPlanGenes& genes) noexcept;

[[nodiscard]] DerivedMorphology DevelopBody(const BodyPlanGenes& genes, double mass_density) noexcept;
[[nodiscard]] MorphologyConsequences ComputeConsequences(const DerivedMorphology& morph) noexcept;

/// Founder variation around the legacy plan; uses only @p rng.
void JitterFounderPlan(BodyPlanGenes& genes, Pcg32& rng) noexcept;

/// Log-normal steps on continuous genes plus segment duplication/loss and leg-pair toggles.
void MutateBodyPlan(BodyPlanGenes& genes, Pcg32& rng, double struct_rate, double sigma) noexcept;

/// Child keeps the donor's segment count; aligned segments and head/limb genes come from either parent.
[[nodiscard]] BodyPlanGenes CrossBodyPlans(const BodyPlanGenes& donor,
                                           const BodyPlanGenes& other,
                                           Pcg32& rng) noexcept;

}  // namespace evolution::genetics
