#include "evolution/genetics/body_plan.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/sim/components/physics.h"

#include <algorithm>
#include <cmath>

#include "evolution/genetics/genome_types.h"

namespace evolution::genetics {

namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kGravity = 9.81;

// Gene ranges, world metres.
constexpr float kMinSegmentLength = 0.06f;
constexpr float kMaxSegmentLength = 0.60f;
constexpr float kMinGirth = 0.06f;
constexpr float kMaxGirth = 0.60f;
constexpr float kMinLegLength = 0.04f;
constexpr float kMaxLegLength = 1.20f;
constexpr float kMinLegThickness = 0.015f;
constexpr float kMaxLegThickness = 0.15f;
constexpr float kMaxNeck = 0.80f;
constexpr float kMaxTail = 0.90f;
constexpr float kMinMouth = 0.10f;

// Reference values are the median default founder (1000 founders, measured with
// the founder generator). Calibration matches the pre-body-plan founder phenotype
// as measured in the default world (tick 1, seeds 1-2): median mass ~1.6 kg, top
// speed ~11.5 m/s, movement efficiency 1.13, and maintenance without a structural
// surcharge. Only the scaling exponents come from the cited laws.
constexpr double kReferenceHip = 0.27;
constexpr double kReferenceSpeed = 11.5;
// Muscle area per kg of the reference body (0.00664 per kg^(2/3) at 1.573 kg).
constexpr double kReferenceStrengthToWeight = 0.0057094;
// ~1.2 g for the reference body: small runners reach about 1-1.5 g (was 3 g,
// which read as instant dashes).
constexpr double kReferenceAcceleration = 12.0;
constexpr double kReferenceMass = 1.573;
constexpr double kReferenceTrunk = 0.57;
constexpr double kReferenceTurnRate = 3.2;
// Median founder structural maintenance before normalisation.
constexpr double kReferenceStructuralBasal = 1.1126;
// Pre-body-plan founders moved with median efficiency 1.13; transport cost keeps it.
constexpr double kReferenceTransportCost = 1.0 / 1.13;
constexpr double kMinimumMass = 0.5;
constexpr double kMaximumPlanarSpeed = 12.0;

// Legacy volume-to-mass factor, scaled 1.2x so founder masses (and the energy
// reserve, Kleiber basal and reproduction thresholds that follow mass) match the
// pre-body-plan founders.
constexpr double kVolumeToMass = 1.2 * 0.001 / (kBodyLengthScale * kBodyLengthScale * kBodyLengthScale);

[[nodiscard]] double Cylinder(double diameter, double length) noexcept {
    return kPi * 0.25 * diameter * diameter * length;
}

[[nodiscard]] double HipHeight(double mean_leg_length) noexcept { return 0.9 * mean_leg_length; }

/// Effective hip height for Froude scaling; legless bodies undulate at a quarter girth.
[[nodiscard]] double EffectiveHip(const DerivedMorphology& m) noexcept {
    return m.leg_pairs > 0 ? m.hip_height : 0.25 * m.max_girth;
}

/// Muscle cross-section per unit mass: force scales with area (L^2) and mass with L^3, so
/// acceleration falls as mass^(-1/3) for similar bodies (square-cube law). Dividing by
/// mass^(2/3) cancelled size, so small prey could not out-accelerate large predators.
[[nodiscard]] double StrengthToWeight(const DerivedMorphology& m) noexcept {
    const double muscle = m.leg_pairs > 0
                              ? m.leg_pairs * m.mean_leg_thickness * m.mean_leg_thickness
                              : 0.04 * m.max_girth * m.max_girth;
    return muscle / std::max(kMinimumMass, m.mass);
}

[[nodiscard]] float LogStep(float value, Pcg32& rng, double sigma, float lo, float hi) noexcept {
    const double stepped = static_cast<double>(value) * std::exp(rng.normal(0.0, sigma));
    return static_cast<float>(std::clamp(stepped, static_cast<double>(lo), static_cast<double>(hi)));
}

/// Additive step for genes whose range includes zero (neck, tail, armour).
[[nodiscard]] float AddStep(float value, Pcg32& rng, double sigma, float lo, float hi) noexcept {
    const double stepped = static_cast<double>(value) + rng.normal(0.0, sigma) * (hi - lo) * 0.25;
    return static_cast<float>(std::clamp(stepped, static_cast<double>(lo), static_cast<double>(hi)));
}

void DuplicateSegment(BodyPlanGenes& genes, std::size_t index) noexcept {
    if (genes.segment_count >= kMaxBodySegments) return;
    for (std::size_t i = genes.segment_count; i > index + 1; --i) genes.segments[i] = genes.segments[i - 1];
    genes.segments[index + 1] = genes.segments[index];
    ++genes.segment_count;
}

void RemoveSegment(BodyPlanGenes& genes, std::size_t index) noexcept {
    if (genes.segment_count <= 1) return;
    for (std::size_t i = index; i + 1 < genes.segment_count; ++i) genes.segments[i] = genes.segments[i + 1];
    --genes.segment_count;
}

template <typename SegmentT>
SegmentGenes SegmentFrom(const SegmentT& s) noexcept {
    return SegmentGenes{s.length, s.girth, s.legs, s.leg_length, s.leg_thickness};
}

}  // namespace

BodyPlanGenes ReferenceBodyPlan() noexcept {
    BodyPlanGenes genes{};
    genes.segment_count = 2;
    for (std::size_t i = 0; i < 2; ++i) genes.segments[i] = SegmentGenes{0.285f, 0.32f, true, 0.36f, 0.065f};
    genes.neck_length = 0.18f;
    genes.armour = 0.15f;
    return genes;
}

BodyPlanGenes LegacyBodyPlan(evolution::genome::ShapeType shape, float x, float y, float z) noexcept {
    BodyPlanGenes genes{};
    switch (shape) {
        case evolution::genome::ShapeType::Sphere: {
            // Hexapod crawler with a compact three-segment trunk.
            const float r = std::max(0.05f, x);
            genes.segment_count = 3;
            for (std::size_t i = 0; i < 3; ++i) genes.segments[i] = SegmentGenes{0.75f * r, 0.95f * r, true, 0.85f * r, 0.15f * r};
            genes.neck_length = 0.25f * r;
            genes.tail_length = 0.15f * r;
            genes.armour = 0.35f;
            genes.mouth = 0.45f;
            break;
        }
        case evolution::genome::ShapeType::CapsuleY: {
            // Long-legged biped; the capsule's height becomes leg and neck.
            const float r = std::max(0.05f, x);
            const float hh = std::max(0.05f, y);
            genes.segment_count = 1;
            genes.segments[0] = SegmentGenes{std::max(2.0f * r, 0.6f * hh), 2.0f * r, true, hh, 0.5f * r};
            genes.neck_length = 0.5f * hh;
            genes.tail_length = 0.6f * hh;
            genes.armour = 0.0f;
            genes.mouth = 0.5f;
            break;
        }
        case evolution::genome::ShapeType::Box:
        default: {
            // Athletic quadruped; proportions stay balanced under volume-conserving development.
            const float hx = std::max(0.05f, x);
            const float hy = std::max(0.05f, y);
            const float hz = std::max(0.05f, z);
            const float girth = 1.25f * std::sqrt(hy * hz);
            genes.segment_count = 2;
            for (std::size_t i = 0; i < 2; ++i) genes.segments[i] = SegmentGenes{hx, girth, true, 1.25f * hy, 0.25f * hz};
            genes.neck_length = 0.6f * hy;
            genes.tail_length = 0.45f * hx;
            genes.armour = 0.15f;
            genes.mouth = 0.55f;
            break;
        }
    }
    SanitizeBodyPlan(genes);
    return genes;
}

BodyPlanGenes PlanGenes(const evolution::genome::Body& body) noexcept {
    const auto* plan = body.plan();
    if (plan == nullptr || plan->segments() == nullptr || plan->segments()->size() == 0) {
        const auto* size = body.size();
        return LegacyBodyPlan(body.shape(), size ? size->x() : 0.25f, size ? size->y() : 0.0f, size ? size->z() : 0.0f);
    }
    BodyPlanGenes genes{};
    const auto count = std::min<std::size_t>(plan->segments()->size(), kMaxBodySegments);
    genes.segment_count = static_cast<std::uint8_t>(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* s = plan->segments()->Get(static_cast<flatbuffers::uoffset_t>(i));
        genes.segments[i] = SegmentGenes{s->length(), s->girth(), s->legs(), s->leg_length(), s->leg_thickness()};
    }
    genes.neck_length = plan->neck_length();
    genes.tail_length = plan->tail_length();
    genes.armour = plan->armour();
    genes.mouth = plan->mouth();
    SanitizeBodyPlan(genes);
    return genes;
}

BodyPlanGenes PlanGenes(const evolution::genome::BodyT& body) noexcept {
    const auto* plan = body.plan.get();
    if (plan == nullptr || plan->segments.empty()) {
        const auto* size = body.size.get();
        return LegacyBodyPlan(body.shape, size ? size->x : 0.25f, size ? size->y : 0.0f, size ? size->z : 0.0f);
    }
    BodyPlanGenes genes{};
    const auto count = std::min<std::size_t>(plan->segments.size(), kMaxBodySegments);
    genes.segment_count = static_cast<std::uint8_t>(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (plan->segments[i]) genes.segments[i] = SegmentFrom(*plan->segments[i]);
    }
    genes.neck_length = plan->neck_length;
    genes.tail_length = plan->tail_length;
    genes.armour = plan->armour;
    genes.mouth = plan->mouth;
    SanitizeBodyPlan(genes);
    return genes;
}

std::unique_ptr<evolution::genome::BodyPlanT> MakeBodyPlanT(const BodyPlanGenes& genes) {
    auto plan = std::make_unique<evolution::genome::BodyPlanT>();
    plan->segments.reserve(genes.segment_count);
    for (std::size_t i = 0; i < genes.segment_count; ++i) {
        const auto& s = genes.segments[i];
        auto segment = std::make_unique<evolution::genome::BodySegmentT>();
        segment->length = s.length;
        segment->girth = s.girth;
        segment->legs = s.legs;
        segment->leg_length = s.leg_length;
        segment->leg_thickness = s.leg_thickness;
        plan->segments.push_back(std::move(segment));
    }
    plan->neck_length = genes.neck_length;
    plan->tail_length = genes.tail_length;
    plan->armour = genes.armour;
    plan->mouth = genes.mouth;
    return plan;
}

void SanitizeBodyPlan(BodyPlanGenes& genes) noexcept {
    genes.segment_count = static_cast<std::uint8_t>(
        std::clamp<std::size_t>(genes.segment_count, 1, kMaxBodySegments));
    const auto fix = [](float v, float lo, float hi) { return std::isfinite(v) ? std::clamp(v, lo, hi) : lo; };
    for (auto& s : genes.segments) {
        s.length = fix(s.length, kMinSegmentLength, kMaxSegmentLength);
        s.girth = fix(s.girth, kMinGirth, kMaxGirth);
        s.leg_length = fix(s.leg_length, kMinLegLength, kMaxLegLength);
        s.leg_thickness = fix(s.leg_thickness, kMinLegThickness, kMaxLegThickness);
    }
    genes.neck_length = fix(genes.neck_length, 0.0f, kMaxNeck);
    genes.tail_length = fix(genes.tail_length, 0.0f, kMaxTail);
    genes.armour = fix(genes.armour, 0.0f, 1.0f);
    genes.mouth = fix(genes.mouth, kMinMouth, 1.0f);
}

DerivedMorphology DevelopBody(const BodyPlanGenes& genes, double mass_density) noexcept {
    DerivedMorphology m{};
    m.segment_count = genes.segment_count;
    double trunk_volume = 0.0;
    double limb_volume = 0.0;
    double leg_length_sum = 0.0;
    double leg_thickness_sum = 0.0;
    double max_leg = 0.0;
    for (std::size_t i = 0; i < genes.segment_count; ++i) {
        const auto& s = genes.segments[i];
        m.trunk_length += s.length;
        m.max_girth = std::max(m.max_girth, static_cast<double>(s.girth));
        trunk_volume += Cylinder(s.girth, s.length);
        if (s.legs) {
            ++m.leg_pairs;
            leg_length_sum += s.leg_length;
            leg_thickness_sum += s.leg_thickness;
            max_leg = std::max(max_leg, static_cast<double>(s.leg_length));
            limb_volume += 2.0 * Cylinder(s.leg_thickness, s.leg_length);
        }
    }
    const double head_girth = genes.segments[0].girth;
    const double tail_girth = genes.segments[genes.segment_count - 1].girth;
    const double head_radius = 0.35 * head_girth;
    m.neck_length = genes.neck_length;
    m.tail_length = genes.tail_length;
    m.armour = genes.armour;
    m.mouth = genes.mouth;
    const double head_volume = (4.0 / 3.0) * kPi * head_radius * head_radius * head_radius * (0.7 + 0.6 * genes.mouth);
    const double neck_volume = Cylinder(0.4 * head_girth, genes.neck_length);
    const double tail_volume = 0.6 * Cylinder(0.3 * tail_girth, genes.tail_length);
    const double shell_volume = 0.35 * genes.armour * trunk_volume;
    const double volume = trunk_volume + limb_volume + head_volume + neck_volume + tail_volume + shell_volume;
    const double density = std::clamp(mass_density, 50.0, 2000.0);
    m.mass = std::max(kMinimumMass, density * volume * kVolumeToMass);

    if (m.leg_pairs > 0) {
        m.hip_height = HipHeight(leg_length_sum / m.leg_pairs);
        m.mean_leg_thickness = leg_thickness_sum / m.leg_pairs;
    }
    m.com_height = m.hip_height + 0.5 * m.max_girth;
    // A single pair stands narrow; two or more pairs splay into a wider stance.
    const double splay = m.leg_pairs == 0 ? 0.0 : (m.leg_pairs == 1 ? 0.1 : 0.3) * max_leg;
    m.support_half_width = 0.5 * m.max_girth + splay;
    m.length = m.trunk_length + 2.0 * head_radius + 0.7 * genes.neck_length + 0.6 * genes.tail_length;
    m.height = m.hip_height + m.max_girth + 0.6 * genes.neck_length;
    m.width = m.max_girth + 2.0 * splay;

    const double elongation = std::clamp((m.trunk_length / std::max(0.01, m.max_girth) - 1.5) / 4.5, 0.0, 1.0);
    const double tail_fraction = genes.tail_length / std::max(0.01, genes.tail_length + m.trunk_length);
    m.swim_form = std::clamp(0.45 * elongation + 0.7 * tail_fraction + (m.leg_pairs == 0 ? 0.3 : 0.0) -
                                 0.05 * m.leg_pairs,
                             0.0, 1.0);
    return m;
}

MorphologyConsequences ComputeConsequences(const DerivedMorphology& m) noexcept {
    MorphologyConsequences c{};
    // Dynamic similarity: equal Froude number v^2/(g h) => v ~ sqrt(g h) (Alexander & Jayes 1983).
    const double froude_speed = std::sqrt(kGravity * std::max(0.01, EffectiveHip(m)));
    const double reference_froude_speed = std::sqrt(kGravity * kReferenceHip);
    const double extra_pairs = std::max(0, static_cast<int>(m.leg_pairs) - 2);
    c.max_speed = std::clamp(kReferenceSpeed * froude_speed / reference_froude_speed / (1.0 + 0.06 * extra_pairs),
                             1.5, kMaximumPlanarSpeed);
    c.acceleration = std::clamp(kReferenceAcceleration * StrengthToWeight(m) / kReferenceStrengthToWeight,
                                3.0, 20.0);
    c.turn_rate = std::clamp(kReferenceTurnRate * std::sqrt(kReferenceTrunk / std::max(0.15, m.trunk_length)), 1.2, 4.8);
    c.traction = m.leg_pairs == 0 ? 0.9 : std::clamp(0.7 + 0.15 * std::min<int>(m.leg_pairs, 4), 0.5, 1.45);
    // Static tipping ratio: higher centre of mass over a narrower stance handles slopes worse.
    const double tipping = m.com_height / std::max(0.02, m.support_half_width);
    c.slope_penalty = std::clamp(0.25 + 0.12 * tipping, 0.15, 0.85);
    c.wading_depth = std::max(0.20, 0.9 * m.hip_height);
    c.aquatic_mobility = std::clamp(0.15 + 1.2 * m.swim_form, 0.0, 1.55);
    // Cost of transport per kg per metre ~ mass^-0.32 (Taylor, Heglund & Maloiy 1982),
    // so energy per metre ~ mass^0.68 relative to the reference body.
    c.transport_cost_scale = std::clamp(kReferenceTransportCost * std::pow(m.mass / kReferenceMass, 0.68), 0.2, 8.0);
    c.structural_basal_scale = std::clamp((1.0 + 0.035 * m.leg_pairs + 0.02 * (m.segment_count - 1) +
                                               0.12 * m.armour + 0.08 * (m.mouth - 0.5)) /
                                              kReferenceStructuralBasal,
                                          0.8, 1.45);
    c.feeding_reach = std::clamp(1.0 + 0.4 * m.trunk_length + 1.6 * m.neck_length, 1.0, 3.0);
    c.feeding_rate_scale = 0.55 + 0.9 * m.mouth;
    c.attack_power_scale = 0.6 + 0.8 * m.mouth;
    c.damage_taken_scale = 1.0 - 0.6 * m.armour;
    return c;
}

void JitterFounderPlan(BodyPlanGenes& genes, Pcg32& rng) noexcept {
    for (std::size_t i = 0; i < genes.segment_count; ++i) {
        auto& s = genes.segments[i];
        s.length = LogStep(s.length, rng, 0.15, kMinSegmentLength, kMaxSegmentLength);
        s.girth = LogStep(s.girth, rng, 0.15, kMinGirth, kMaxGirth);
        s.leg_length = LogStep(s.leg_length, rng, 0.15, kMinLegLength, kMaxLegLength);
        s.leg_thickness = LogStep(s.leg_thickness, rng, 0.15, kMinLegThickness, kMaxLegThickness);
    }
    genes.neck_length = AddStep(genes.neck_length, rng, 0.3, 0.0f, kMaxNeck);
    genes.tail_length = AddStep(genes.tail_length, rng, 0.3, 0.0f, kMaxTail);
    genes.armour = AddStep(genes.armour, rng, 0.3, 0.0f, 1.0f);
    genes.mouth = AddStep(genes.mouth, rng, 0.3, kMinMouth, 1.0f);
    const double structural = rng.next_unit();
    const auto pick = static_cast<std::size_t>(rng.next_u32() % genes.segment_count);
    if (structural < 0.15) {
        DuplicateSegment(genes, pick);
    } else if (structural < 0.30) {
        RemoveSegment(genes, pick);
    }
    if (rng.next_unit() < 0.15) {
        auto& s = genes.segments[rng.next_u32() % genes.segment_count];
        s.legs = !s.legs;
    }
    // Standing variation in serial homology: some founders carry reduced (front pair only) or lost
    // leg pairs on a longer, slimmer trunk with a longer tail, so walking, wading and swimming
    // forms all start in the population and selection decides between them. Stretching segments
    // 1.3x while thinning them 0.85x keeps trunk volume, and so mass, within 6%.
    if (rng.next_unit() < 0.15) {
        const bool legless = rng.next_unit() < 0.5;
        for (std::size_t i = 0; i < genes.segment_count; ++i) {
            auto& s = genes.segments[i];
            if (legless || i > 0) s.legs = false;
            s.length *= 1.3f;
            s.girth *= 0.85f;
        }
        genes.tail_length = std::max(genes.tail_length, static_cast<float>(0.5 * (1.0 + rng.next_unit()) * kMaxTail));
    }
    SanitizeBodyPlan(genes);
}

void MutateBodyPlan(BodyPlanGenes& genes, Pcg32& rng, double struct_rate, double sigma) noexcept {
    const auto maybe = [&](double rate) { return rng.next_unit() < rate; };
    for (std::size_t i = 0; i < genes.segment_count; ++i) {
        auto& s = genes.segments[i];
        if (maybe(struct_rate)) s.length = LogStep(s.length, rng, sigma, kMinSegmentLength, kMaxSegmentLength);
        if (maybe(struct_rate)) s.girth = LogStep(s.girth, rng, sigma, kMinGirth, kMaxGirth);
        // Leg genes keep mutating while a segment is legless (cryptic variation).
        if (maybe(struct_rate)) s.leg_length = LogStep(s.leg_length, rng, sigma, kMinLegLength, kMaxLegLength);
        if (maybe(struct_rate)) s.leg_thickness = LogStep(s.leg_thickness, rng, sigma, kMinLegThickness, kMaxLegThickness);
    }
    if (maybe(struct_rate)) genes.neck_length = AddStep(genes.neck_length, rng, sigma, 0.0f, kMaxNeck);
    if (maybe(struct_rate)) genes.tail_length = AddStep(genes.tail_length, rng, sigma, 0.0f, kMaxTail);
    if (maybe(struct_rate)) genes.armour = AddStep(genes.armour, rng, sigma, 0.0f, 1.0f);
    if (maybe(struct_rate)) genes.mouth = AddStep(genes.mouth, rng, sigma, kMinMouth, 1.0f);
    // Serial homology: whole segments duplicate or drop out; leg pairs appear or vanish.
    if (maybe(0.4 * struct_rate)) DuplicateSegment(genes, rng.next_u32() % genes.segment_count);
    if (maybe(0.4 * struct_rate)) RemoveSegment(genes, rng.next_u32() % genes.segment_count);
    if (maybe(0.6 * struct_rate)) {
        auto& s = genes.segments[rng.next_u32() % genes.segment_count];
        s.legs = !s.legs;
    }
    SanitizeBodyPlan(genes);
}

BodyPlanGenes CrossBodyPlans(const BodyPlanGenes& donor, const BodyPlanGenes& other, Pcg32& rng) noexcept {
    BodyPlanGenes child = donor;
    for (std::size_t i = 0; i < child.segment_count && i < other.segment_count; ++i) {
        if (rng.next_unit() < 0.5) child.segments[i] = other.segments[i];
    }
    if (rng.next_unit() < 0.5) child.neck_length = other.neck_length;
    if (rng.next_unit() < 0.5) child.tail_length = other.tail_length;
    if (rng.next_unit() < 0.5) child.armour = other.armour;
    if (rng.next_unit() < 0.5) child.mouth = other.mouth;
    return child;
}

}  // namespace evolution::genetics
