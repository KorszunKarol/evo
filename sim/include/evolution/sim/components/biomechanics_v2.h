#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "evolution/genetics/body_plan_genes.h"

namespace evolution::sim::biomechanics_v2 {
using Count = std::int64_t;
constexpr double dt = 1.0 / 60.0;
constexpr Count per_joule = 1000000;            // microjoules
constexpr Count plant_energy = 80 * per_joule;  // per gram of nutrient-equivalent tissue
constexpr Count tissue_energy = 55 * per_joule;
constexpr Count charge_density = 600 * per_joule;
constexpr double efficiency = 0.25;
inline constexpr double uJ_per_energy_unit = 1000.0 * per_joule;
enum Tissue { muscle, shell, gut, eye, jaw, reserve, tissues };

struct Genome {
    double adult_kg;
    std::array<double, tissues> f;
    double fibre;  // share of digestive catalyst allocated to plant substrate
};
// Dyadic shares sum exactly to one. At supported masses, grams times the
// integer numerator fits below 2^53, so even the expressed tissue grams are exact.
Genome reference_genome();
void allocate(std::array<double, tissues>& f);
struct BodyBudgetV2 {
    int grams;  // funded soma, including the charge-bearing tissue
    Count charge_uJ;
    int brood_g;  // funded, attached embryonic tissue
    Genome allocation;
};
struct LocomotionWrenchV2 {
    double forward, lateral, yaw;  // newtons, newtons, newton metres
};
struct CarcassPoolV2 {
    std::uint64_t id;
    int grams;
    Count energy_uJ;
    double surface_N_m;
};
struct SolarPatchFluxV2 {
    int plant_g, mineral_g;
    Count incident_uJ;
    Count excitation_uJ;
};

struct Shape {
    double kg, x, width, arm, inertia, drag, force, power, basal;
    double line_load, shell_m, gape_g_s, gut_g_s, aperture_m2, terminal;
};
Count capacity(int grams, const Genome& g);
Count portion(Count total, int grams, int part);
Count uj(double joules);

// food_g is retained, unconverted gut food: central ballast with mechanical mass and trunk volume,
// but neither tissue nor brood, so it adds no maintenance, health or reproductive material.
Shape express(const BodyBudgetV2& body, int food_g = 0);

// Funded body-plan geometry (analysis/bodyplan_physics). Lengths in metres; x runs forward
// from the rear trunk face, heights from the substrate. Inactive segment slots stay zero.
struct SegmentGeometry {
    double x_m{}, length_m{}, diameter_m{};
    double leg_length_m{}, leg_diameter_m{}, knee_offset_m{}, shell_depth_m{};
    bool legs{};
};
struct MotorEndpoint {
    double force_N{}, power_W{}, drag_kg_m{}, terminal_m_s{};
};
struct PlanGeometry {
    std::array<SegmentGeometry, 8> segments{};
    std::uint8_t segment_count{}, leg_pairs{};
    double trunk_length_m{}, trunk_width_m{}, hip_m{}, com_x_m{};
    double length_m{}, head_top_m{}, reach_height_m{}, reach_forward_m{};
    double head_radius_m{}, neck_m{}, neck_diameter_m{}, tail_m{}, tail_diameter_m{};
    double arm_m{}, inertia_kg_m2{}, leg_drag_kg_m{}, shell_volume_fraction{};
    double shell_m{};  // weakest trunk sleeve: the single contact-assay surface
    double mouth{};    // sanitized mouth gene: gape opening share
    double dry_froude_m_s{};  // kinematic dry stride ceiling sqrt(g * (4*hip + 0.08*width))
    MotorEndpoint dry{}, wet{};
};
// The load of one medium mix at the body's immersion depth above its support plane.
struct MediumLoad {
    double force_N, power_W, drag_kg_m;
    double yaw_quadratic_kg_m2, yaw_linear_kg_m2_s;
    double immersion;  // floated trunk fraction u in [0, 1]
    double froude_limit_m_s{0.0};  // dry/wading stride speed cap (0 = uncapped in deep water)
};
// Volume-normalised development of a sanitized plan at the funded soma, carrying brood and food.
PlanGeometry develop(const BodyBudgetV2& body, const genetics::BodyPlanGenes& plan, int food_g = 0) noexcept;
// Mouth height with the trunk on its legs and the neck raised: no rearing and no jump, which both
// push against the ground.
[[nodiscard]] inline double standing_reach_m(const PlanGeometry& g) noexcept {
    return g.hip_m + .5 * g.trunk_width_m + g.neck_m + 2.0 * g.head_radius_m;
}
// The developed body as a viewer draws it: the unit-soma geometry (1 kg, nothing carried) depends
// only on the plan, scaled isotropically by soma_scale = cbrt(soma kg). Carried brood and food
// dilate the trunk radially by brood_wide, and the dermal sleeve is shell_sleeve of the dilated
// trunk radius.
struct UnitSomaPlan {
    PlanGeometry unit{};
    double soma_scale{}, brood_wide{1.0}, shell_sleeve{};
};
UnitSomaPlan unit_soma(const BodyBudgetV2& body, const genetics::BodyPlanGenes& plan, int food_g = 0) noexcept;
Shape express(const BodyBudgetV2& body, const PlanGeometry& geometry, int food_g = 0) noexcept;
MediumLoad medium(const PlanGeometry& geometry, double immersion_depth_m, double planar_speed_m_s) noexcept;

struct BodyVisualV2 {
    double length_m, width_m, shell_m, limb_radius_m, mouth_diameter_m, eye_diameter_m;
    double reserve_volume_m3, brood_volume_m3;
};
BodyVisualV2 visual(const BodyBudgetV2& b, const Shape& s);
BodyVisualV2 visual(const BodyBudgetV2& b, const Shape& s, const PlanGeometry& geometry);
struct SensorGrantV2 {
    int rays;
    std::uint32_t network_ops;
    Count debit_uJ;
};
// One exposure uses 32 neural operations; both consumers share throughput and charge.
// The caller books this debit as heat before exposing the two eyes or running the network.
SensorGrantV2 sensory_grant(const BodyBudgetV2& b, const Shape& s, int wanted_rays, std::uint32_t wanted_ops,
                            double elapsed_s);

struct Motion {
    double x{0.0}, y{0.0}, vx{0.0}, vy{0.0}, heading{0.0}, omega{0.0};
};
Count kinetic(const Shape& s, const Motion& m);
struct Work {
    Count debit, heat;
};
Work step(const Shape& s, Motion& m, LocomotionWrenchV2 w, Count available);
// The same paid impulse with the force, power and damping of the medium the body is in.
Work step(const Shape& s, const MediumLoad& load, Motion& m, LocomotionWrenchV2 w, Count available);
// For a material with line resistance Y (N/m), only excess jaw load cuts.
double jaw_cut_rate(const Shape& s, double resistance) noexcept;
// One held bolus occupies the funded gut until a matching catalyst site takes it, so an
// unmatched share delays the cut flow. q is wet-equivalent g/s in this assay.
double oral_rate(const Shape& s, const Genome& g, double resistance, bool plant);
// Skin and shell have the same resistance law for browse and animal contact.
double surface_resistance(const Shape& shape);
Count cutting_work(int grams, double resistance);
Count contact_wound(Count work, double load, double resistance);
double lifespan(double reference_seconds, double adult_kg);
double energy_units(Count energy);
Count microjoules(double energy);

struct TissuePortion {
    int grams;
    Count energy_uJ;
};
TissuePortion take(CarcassPoolV2& pool, int grams);

}  // namespace evolution::sim::biomechanics_v2

namespace evolution::sim {

struct BiomechanicsV2 {
    biomechanics_v2::BodyBudgetV2 budget{};
    biomechanics_v2::Shape shape{};
    // Sanitized physical plan (the reference plan in neutral controls), re-developed on every
    // soma or brood change. Without a plan the body expresses the budget-only law.
    genetics::BodyPlanGenes plan{};
    biomechanics_v2::PlanGeometry geometry{};
    bool has_plan{false};
    double yaw_rate{0.0};
    double mouth_carry_g{0.0};
    std::uint64_t mouth_lock{0};
    biomechanics_v2::Count wound_uJ{0};
    int birth_g{0};
    int food_g{0};
    std::uint64_t plant_lock{0};
    std::uint64_t strike_lock{0};
    double plant_carry_g{0.0};
    double strike_carry_g{0.0};
    biomechanics_v2::Count heat_uJ{0};
    biomechanics_v2::Count kinetic_uJ{0};
    std::uint32_t optical_ops{0};
    double recent_plant_eu{0.0};
    std::uint64_t plant_intake_tick{0};
};

// True while the animal still needs material grams to finish growing its adult soma or
// funding its current brood (even when charge is already at capacity).
[[nodiscard]] inline bool needs_material(const BiomechanicsV2& body) noexcept {
    const int adult = static_cast<int>(std::llround(1000.0 * body.budget.allocation.adult_kg));
    const int missing = std::max(0, adult - body.budget.grams) +
                        std::max(0, body.birth_g - body.budget.brood_g);
    return body.food_g < missing;
}

}  // namespace evolution::sim
