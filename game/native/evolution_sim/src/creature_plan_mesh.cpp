#include "evolution/godot_extension/creature_plan_mesh.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <vector>

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3.hpp>

namespace evolution::godot_extension {
namespace {

using godot::Vector2;
using godot::Vector3;

constexpr int kPlanStrideMin = 80;
constexpr int kMaxSegments = 8;
constexpr int kMaxFeet = 16;
constexpr int kMaxPivots = 35;

enum RegionId : std::uint8_t {
    kRegionTrunk = 0,
    kRegionNeck = 1,
    kRegionTail = 2,
    kRegionHead = 3,
    kRegionJaw = 4,
    kRegionEye = 5,
    kRegionPlate = 6,
    kRegionLeg = 7,
};

struct Ring {
    float axial{0.0F};
    float c1{0.0F};
    float c2{0.0F};
    float r1{0.0F};
    float r2{0.0F};
};

struct SweepPart {
    RegionId region{kRegionTrunk};
    int sides{16};
    std::uint8_t bone0{0};
    std::uint8_t bone1{0};
    float knee_y{0.0F};
    float root_y{0.0F};
    float drop{0.0F};
    float ref_len{0.05F};
    bool is_leg{false};
    bool fixed_anchor{false};
    Vector3 anchor_point{};
    std::vector<Ring> rings;
};

struct SegmentPlan {
    float length{0.0F};
    float girth{0.0F};
    float leg_length{0.0F};
    float leg_thickness{0.0F};
    bool legs{false};
};

[[nodiscard]] Vector3 sweep_to_world(const SweepPart& part, float a, float b, float c) noexcept {
    if (part.is_leg) {
        return Vector3(-b, a, c);
    }
    return Vector3(a, b, c);
}

[[nodiscard]] float interp_ring(const std::vector<Ring>& rings, float axial, float Ring::*field) noexcept {
    if (rings.empty()) return 0.0F;
    if (axial <= rings.front().axial) return rings.front().*field;
    if (axial >= rings.back().axial) return rings.back().*field;
    for (std::size_t i = 0; i + 1 < rings.size(); ++i) {
        if (axial <= rings[i + 1].axial) {
            const float span = rings[i + 1].axial - rings[i].axial;
            const float t = span > 1e-8F ? (axial - rings[i].axial) / span : 0.0F;
            return rings[i].*field + (rings[i + 1].*field - rings[i].*field) * t;
        }
    }
    return rings.back().*field;
}

[[nodiscard]] bool is_finite_nonneg(float v) noexcept {
    return std::isfinite(v) && v >= 0.0F;
}

[[nodiscard]] bool is_finite_pos(float v) noexcept {
    return std::isfinite(v) && v > 1e-6F;
}

struct PlanGeometry {
    std::vector<Vector3> pos;
    std::vector<Vector3> nrm;
    std::vector<float> anchor;
    std::vector<std::uint8_t> skin;
    std::vector<float> ref_cavity;
    std::vector<std::int32_t> indices;
    std::array<Vector3, kMaxPivots> bone_pivots{};
    std::array<Vector3, kMaxFeet> feet{};
    float com{0.0F};
    float front{0.0F};
    float cy{0.0F};
    float face{0.0F};
    float hy{0.0F};
    float head_r{0.0F};
    float trunk_length{0.0F};
    float neck{0.0F};
    float tail{0.0F};
    float max_girth{0.0F};
    float armour{0.0F};
    int leg_count{0};
    int leg_pairs{0};
    int seg_count{0};
};

// A closed tube: `rings` loops of `sides` vertices, then the two cap centres. Every vertex carries
// its own anchor and sweep-axial coordinate.
struct TubeGrid {
    int rings{0};
    int sides{0};
    std::vector<Vector3> world;
    std::vector<Vector3> anchor;
    std::vector<float> axial;
};

void emit_tube(const SweepPart& part, const TubeGrid& grid, PlanGeometry& out) {
    const int n_rings = grid.rings;
    const int sides = grid.sides;
    if (n_rings < 2 || sides < 3) return;
    const int local_v_count = n_rings * sides + 2;
    const int base_v = static_cast<int>(out.pos.size());
    const int cap0 = n_rings * sides;
    const int cap1 = cap0 + 1;
    const auto at = [&](int i) -> const Vector3& { return grid.world[static_cast<std::size_t>(i)]; };

    std::vector<std::array<int, 3>> tris;
    tris.reserve(static_cast<std::size_t>(2 * n_rings * sides));
    for (int r = 0; r + 1 < n_rings; ++r) {
        const int row0 = r * sides;
        const int row1 = (r + 1) * sides;
        for (int s = 0; s < sides; ++s) {
            const int sn = (s + 1) % sides;
            const int a = row0 + s;
            const int b = row0 + sn;
            const int c = row1 + s;
            const int d = row1 + sn;
            tris.push_back({a, b, c});
            tris.push_back({b, d, c});
        }
    }
    for (int s = 0; s < sides; ++s) {
        const int sn = (s + 1) % sides;
        tris.push_back({s, cap0, sn});
        const int last = (n_rings - 1) * sides;
        tris.push_back({last + s, last + sn, cap1});
    }

    std::vector<Vector3> normals(static_cast<std::size_t>(local_v_count), Vector3(0, 0, 0));
    double signed_vol = 0.0;
    for (const auto& t : tris) {
        const Vector3& p0 = at(t[0]);
        const Vector3& p1 = at(t[1]);
        const Vector3& p2 = at(t[2]);
        const Vector3 fn = (p1 - p0).cross(p2 - p0);
        normals[static_cast<std::size_t>(t[0])] += fn;
        normals[static_cast<std::size_t>(t[1])] += fn;
        normals[static_cast<std::size_t>(t[2])] += fn;
        signed_vol += static_cast<double>(p0.dot(fn));
    }
    const bool flip = signed_vol < 0.0;

    float knee_blend_width = 0.02F;
    if (part.is_leg && part.rings.size() >= 4) {
        knee_blend_width = std::max(1e-4F, 2.0F * part.rings[3].r1);
    }

    for (int i = 0; i < local_v_count; ++i) {
        Vector3 n = flip ? -normals[static_cast<std::size_t>(i)] : normals[static_cast<std::size_t>(i)];
        const float len2 = n.length_squared();
        n = len2 > 1e-16F ? n / std::sqrt(len2) : Vector3(0.0F, 1.0F, 0.0F);
        const float ax = grid.axial[static_cast<std::size_t>(i)];
        const Vector3& anchor = grid.anchor[static_cast<std::size_t>(i)];

        std::uint8_t upper_w = 255;
        if (part.is_leg) {
            const float w = std::clamp(0.5F + (ax - part.knee_y) / knee_blend_width, 0.0F, 1.0F);
            upper_w = static_cast<std::uint8_t>(std::lround(w * 255.0F));
        }

        float cavity = 1.0F;
        if (part.region == kRegionJaw) {
            cavity = n.y > 0.2F ? 0.58F : 0.90F;
        } else if (part.region == kRegionHead) {
            cavity = n.y < -0.35F ? 0.65F : 1.0F;
        } else if (part.region == kRegionLeg && part.drop > 1e-4F) {
            const float hip_prox = std::clamp((ax - (part.root_y - 0.25F * part.drop)) / (0.25F * part.drop), 0.0F, 1.0F);
            cavity = 1.0F - 0.32F * hip_prox;
        } else if (part.region == kRegionPlate) {
            cavity = n.y < 0.0F ? 0.72F : 1.0F;
        } else if (part.region == kRegionEye) {
            cavity = 0.85F;
        }

        out.pos.push_back(at(i));
        out.nrm.push_back(n);
        out.anchor.push_back(anchor.x);
        out.anchor.push_back(anchor.y);
        out.anchor.push_back(anchor.z);
        out.skin.push_back(part.bone0);
        out.skin.push_back(part.bone1);
        out.skin.push_back(upper_w);
        out.skin.push_back(static_cast<std::uint8_t>(part.region));
        out.ref_cavity.push_back(part.ref_len);
        out.ref_cavity.push_back(cavity);
    }

    for (const auto& t : tris) {
        if (!flip) {
            out.indices.push_back(base_v + t[2]);
            out.indices.push_back(base_v + t[1]);
            out.indices.push_back(base_v + t[0]);
        } else {
            out.indices.push_back(base_v + t[0]);
            out.indices.push_back(base_v + t[1]);
            out.indices.push_back(base_v + t[2]);
        }
    }
}

void append_part(const SweepPart& part, PlanGeometry& out) {
    const int n_rings = static_cast<int>(part.rings.size());
    const int sides = part.sides;
    if (n_rings < 2 || sides < 3) return;

    TubeGrid grid;
    grid.rings = n_rings;
    grid.sides = sides;
    const std::size_t count = static_cast<std::size_t>(n_rings * sides + 2);
    grid.world.reserve(count);
    grid.anchor.reserve(count);
    grid.axial.reserve(count);

    const float two_pi = 2.0F * std::numbers::pi_v<float>;
    std::vector<float> cos_t(static_cast<std::size_t>(sides));
    std::vector<float> sin_t(static_cast<std::size_t>(sides));
    for (int s = 0; s < sides; ++s) {
        const float theta = two_pi * static_cast<float>(s) / static_cast<float>(sides);
        cos_t[static_cast<std::size_t>(s)] = std::cos(theta);
        sin_t[static_cast<std::size_t>(s)] = std::sin(theta);
    }
    const auto push = [&](float a, float b, float c) {
        grid.world.push_back(sweep_to_world(part, a, b, c));
        grid.axial.push_back(a);
        if (part.fixed_anchor) {
            grid.anchor.push_back(part.anchor_point);
        } else {
            grid.anchor.push_back(sweep_to_world(part, a, interp_ring(part.rings, a, &Ring::c1),
                                                 interp_ring(part.rings, a, &Ring::c2)));
        }
    };
    for (const Ring& ring : part.rings) {
        for (int s = 0; s < sides; ++s) {
            push(ring.axial, ring.c1 + ring.r1 * cos_t[static_cast<std::size_t>(s)],
                 ring.c2 + ring.r2 * sin_t[static_cast<std::size_t>(s)]);
        }
    }
    push(part.rings.front().axial, part.rings.front().c1, part.rings.front().c2);
    push(part.rings.back().axial, part.rings.back().c1, part.rings.back().c2);
    emit_tube(part, grid, out);
}

// Exact point of the triangulated trunk sweep at axial x and fractional side index `side`
// (0 = dorsal midline, `sides` = one full turn), on the same two triangles per quad that
// emit_tube draws, so a scute anchored here lies on the rendered skin, not on its ideal ellipse.
[[nodiscard]] Vector3 trunk_skin_point(const SweepPart& trunk, float x, float side) {
    const std::vector<Ring>& rings = trunk.rings;
    const int sides = trunk.sides;
    const float two_pi = 2.0F * std::numbers::pi_v<float>;
    x = std::clamp(x, rings.front().axial, rings.back().axial);
    std::size_t r = 0;
    while (r + 2 < rings.size() && x > rings[r + 1].axial) ++r;
    const float span = rings[r + 1].axial - rings[r].axial;
    const float tx = span > 1e-8F ? std::clamp((x - rings[r].axial) / span, 0.0F, 1.0F) : 0.0F;
    const float wrapped = std::fmod(std::fmod(side, static_cast<float>(sides)) + static_cast<float>(sides),
                                    static_cast<float>(sides));
    const int s0 = std::min(static_cast<int>(std::floor(wrapped)), sides - 1);
    const int s1 = (s0 + 1) % sides;
    const float ts = std::clamp(wrapped - static_cast<float>(s0), 0.0F, 1.0F);
    const auto vertex = [&](std::size_t ring, int s) {
        const float theta = two_pi * static_cast<float>(s) / static_cast<float>(sides);
        const Ring& q = rings[ring];
        return Vector3(q.axial, q.c1 + q.r1 * std::cos(theta), q.c2 + q.r2 * std::sin(theta));
    };
    const Vector3 a = vertex(r, s0);
    const Vector3 b = vertex(r, s1);
    const Vector3 c = vertex(r + 1, s0);
    const Vector3 d = vertex(r + 1, s1);
    if (ts + tx <= 1.0F) {
        return a + (b - a) * ts + (c - a) * tx;
    }
    return d + (c - d) * (1.0F - ts) + (b - d) * (1.0F - tx);
}

// One dorsal scute over a trunk segment: a closed shell whose every vertex sits radially (about
// the trunk axis) `t` metres off the trunk skin point under it, carried in CUSTOM0. Across the
// dorsal arc its outer face is a flat-topped band whose flanks taper into the skin. Along the body
// it rises on a long, gentle leading ramp to the crest at the segment midline, holds briefly and
// rolls off over a rounded trailing ridge that overhangs the next scute's ramp, so consecutive
// scutes overlap like tiles. Its rim and underside stay buried, so at any shell depth the visible
// plate meets the skin with no wall. The crest vertex is exactly ref_len off the midline skin,
// which the shader turns into shell_sleeve x dilated radius.
void append_plate(const SweepPart& trunk, const SegmentPlan& seg, float mid_x, float x_min, float x_max,
                  float axis_y, float armour, PlanGeometry& out) {
    const float crown = (0.08F + 0.04F * armour) * seg.girth;
    const float bury = 0.12F * crown;
    const float underside = 0.42F * crown;
    const float x_front = std::min(mid_x + 0.90F * seg.length, x_max);
    const float x_rear = std::max(mid_x - 0.48F * seg.length, x_min);
    if (!(x_rear < mid_x && mid_x < x_front)) return;

    // Axial samples: every trunk ring under the plate (so the shell follows its facets, including
    // the midline crest ring), split finely across the trailing ridge and coarsely along the ramp.
    std::vector<float> breaks{x_rear};
    for (const Ring& ring : trunk.rings) {
        if (ring.axial > x_rear && ring.axial < x_front) breaks.push_back(ring.axial);
    }
    breaks.push_back(x_front);
    std::vector<float> xs;
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
        const float len = breaks[i + 1] - breaks[i];
        if (len <= 1e-6F) continue;
        const float step = (breaks[i] < mid_x ? 0.075F : 0.20F) * seg.length;
        const int pieces = std::max(1, static_cast<int>(std::ceil(len / step - 1e-3F)));
        for (int k = 0; k < pieces; ++k) {
            xs.push_back(breaks[i] + len * static_cast<float>(k) / static_cast<float>(pieces));
        }
    }
    xs.push_back(x_front);

    // Angular samples on the trunk's side angles, so each plate edge lies in one trunk facet; the
    // dorsal arc widens with the armour gene.
    const int sides = trunk.sides;
    const float side_angle = 2.0F * std::numbers::pi_v<float> / static_cast<float>(sides);
    const int n_half = std::clamp(static_cast<int>(std::lround((0.90F + 0.40F * armour) / side_angle)), 2,
                                  sides / 2 - 2);
    const int n_top = 2 * n_half + 1;
    constexpr int kUnderside = 2;

    const auto smooth = [](float lo, float hi, float v) {
        const float t = std::clamp((v - lo) / (hi - lo), 0.0F, 1.0F);
        return t * t * (3.0F - 2.0F * t);
    };
    const auto across = [&](float u) { return 1.0F - smooth(0.25F, 1.0F, std::abs(u)); };
    const auto along = [&](float s) { return s >= 0.0F ? 1.0F - smooth(0.0F, 1.0F, s) : 1.0F - smooth(0.30F, 1.0F, -s); };
    const auto radial = [&](const Vector3& skin) {
        const Vector3 r(0.0F, skin.y - axis_y, skin.z);
        const float len = r.length();
        return len > 1e-8F ? r / len : Vector3(0.0F, 1.0F, 0.0F);
    };

    TubeGrid grid;
    grid.rings = static_cast<int>(xs.size());
    grid.sides = n_top + kUnderside;
    const std::size_t count = static_cast<std::size_t>(grid.rings * grid.sides + 2);
    grid.world.reserve(count);
    grid.anchor.reserve(count);
    grid.axial.reserve(count);
    const auto push = [&](float x, float side, float t) {
        const Vector3 skin = trunk_skin_point(trunk, x, side);
        grid.world.push_back(skin + radial(skin) * t);
        grid.anchor.push_back(skin);
        grid.axial.push_back(x);
    };
    for (const float x : xs) {
        const float s = x >= mid_x ? (x - mid_x) / (x_front - mid_x) : (x - mid_x) / (mid_x - x_rear);
        const float height = along(std::clamp(s, -1.0F, 1.0F));
        for (int j = 0; j < n_top; ++j) {
            const int k = j - n_half;
            const float u = static_cast<float>(k) / static_cast<float>(n_half);
            push(x, static_cast<float>(k), height * across(u) * (crown + bury) - bury);
        }
        for (int j = 0; j < kUnderside; ++j) {
            const float u = 1.0F - 2.0F * static_cast<float>(j + 1) / static_cast<float>(kUnderside + 1);
            push(x, static_cast<float>(n_half) * u, -underside);
        }
    }
    const float core = -0.5F * (bury + underside);
    push(xs.front(), 0.0F, core);
    push(xs.back(), 0.0F, core);

    SweepPart plate;
    plate.region = kRegionPlate;
    plate.sides = grid.sides;
    plate.ref_len = crown;
    emit_tube(plate, grid, out);
}

[[nodiscard]] bool build_plan_geometry(const float* row, PlanGeometry& g) {
    const float raw_count = row[33];
    const float raw_pairs = row[34];
    if (!std::isfinite(raw_count) || !std::isfinite(raw_pairs)) {
        return false;
    }
    const int seg_count = static_cast<int>(std::lround(raw_count));
    const int leg_pairs = static_cast<int>(std::lround(raw_pairs));
    if (seg_count < 1 || seg_count > kMaxSegments || leg_pairs < 0 || leg_pairs > kMaxSegments) {
        return false;
    }

    const float neck = row[36];
    const float tail = row[37];
    const float armour = row[38];
    const float mouth = row[39];
    if (!is_finite_nonneg(neck) || !is_finite_nonneg(tail) || !is_finite_nonneg(armour) || !std::isfinite(mouth)) {
        return false;
    }
    const float mouth_clamped = std::clamp(mouth, 0.0F, 1.0F);
    const float armour_clamped = std::clamp(armour, 0.0F, 1.0F);

    std::array<SegmentPlan, kMaxSegments> segs{};
    int active_leg_flags = 0;
    float trunk_length = 0.0F;
    float max_girth = 0.0F;
    float min_leg = std::numeric_limits<float>::infinity();
    for (int i = 0; i < seg_count; ++i) {
        const float* b = row + 40 + 5 * i;
        SegmentPlan& s = segs[static_cast<std::size_t>(i)];
        s.length = b[0];
        s.girth = b[1];
        s.leg_length = b[2];
        s.leg_thickness = b[3];
        s.legs = std::isfinite(b[4]) && b[4] > 0.5F;
        if (!is_finite_pos(s.length) || !is_finite_pos(s.girth)) {
            return false;
        }
        if (s.legs) {
            if (!is_finite_pos(s.leg_length) || !is_finite_pos(s.leg_thickness)) {
                return false;
            }
            s.leg_thickness = std::max(s.leg_thickness, s.leg_length / 12.0F);
            min_leg = std::min(min_leg, s.leg_length);
            ++active_leg_flags;
        }
        trunk_length += s.length;
        max_girth = std::max(max_girth, s.girth);
    }
    if (active_leg_flags != leg_pairs) {
        return false;
    }

    const float front_girth = segs[0].girth;
    const float rear_girth = segs[static_cast<std::size_t>(seg_count - 1)].girth;
    const float rear_len = segs[static_cast<std::size_t>(seg_count - 1)].length;
    const float hip = leg_pairs > 0 ? 0.9F * min_leg : 0.0F;
    const float head_r = 0.35F * front_girth;
    const float neck_d = std::max(0.40F * front_girth, neck / 8.0F);
    const float tail_d = std::max(0.32F * front_girth, tail / 12.0F);

    // Longitudinal centre of mass exactly as biomechanics_v2::develop() at zero brood, so the mesh
    // origin is the physics origin. Coordinates run forward from the rear trunk face.
    const auto cylinder = [](double diameter, double length) {
        return std::numbers::pi / 4.0 * diameter * diameter * length;
    };
    std::array<float, kMaxSegments> mid{};
    std::array<float, kMaxSegments> knee_offset{};
    double mass_sum = 0.0;
    double moment = 0.0;
    double front_face = trunk_length;
    for (int i = 0; i < seg_count; ++i) {
        const SegmentPlan& seg = segs[static_cast<std::size_t>(i)];
        const double centre = front_face - 0.5 * seg.length;
        front_face -= seg.length;
        mid[static_cast<std::size_t>(i)] = static_cast<float>(centre);
        const double trunk_v = cylinder(seg.girth, seg.length);
        mass_sum += trunk_v;
        moment += trunk_v * centre;
        if (seg.legs) {
            const double leg = seg.leg_length;
            const double bend = 0.5 * std::sqrt(std::max(0.0, leg * leg - static_cast<double>(hip) * hip));
            const double legs_v = 2.0 * cylinder(seg.leg_thickness, seg.leg_length);
            knee_offset[static_cast<std::size_t>(i)] = static_cast<float>(bend);
            mass_sum += legs_v;
            moment += legs_v * (centre + 0.5 * bend);
        }
    }
    const double neck_v = cylinder(neck_d, neck);
    const double tail_v = cylinder(tail_d, tail);
    const double head_v = 4.0 * std::numbers::pi / 3.0 * static_cast<double>(head_r) * head_r * head_r;
    mass_sum += neck_v + tail_v + head_v;
    moment += neck_v * (trunk_length + 0.4 * neck) + tail_v * (-0.5 * tail) +
              head_v * (trunk_length + 0.8 * neck + head_r);
    const float com = static_cast<float>(moment / mass_sum);

    const float front = trunk_length - com;
    const float rear = -com;
    for (int i = 0; i < seg_count; ++i) {
        mid[static_cast<std::size_t>(i)] -= com;
    }
    const float cy = hip + max_girth * 0.5F;
    const float face = front + 0.8F * neck;
    const float hy = cy + 0.6F * neck;

    const bool has_neck = neck > 1e-4F;
    const bool has_tail = tail > 1e-4F;
    const bool has_plates = armour_clamped > 1e-4F;
    const int plate_count = has_plates ? seg_count : 0;

    // Pre-reserve exact vertex & triangle counts for zero reallocations.
    const int trunk_rings = 2 * seg_count + 5;
    const std::size_t est_v = static_cast<std::size_t>(
        (trunk_rings * 20 + 2) +
        (has_neck ? 4 * 16 + 2 : 0) +
        (has_tail ? 5 * 14 + 2 : 0) +
        (6 * 20 + 2) +
        (4 * 16 + 2) +
        2 * (7 * 16 + 2) +
        plate_count * (14 * 11 + 2) +
        2 * leg_pairs * (7 * 12 + 2));

    g.pos.reserve(est_v);
    g.nrm.reserve(est_v);
    g.anchor.reserve(est_v * 3);
    g.skin.reserve(est_v * 4);
    g.ref_cavity.reserve(est_v * 2);
    g.indices.reserve(est_v * 6);

    // 1. Sculpted organic trunk (rear -> front) with rounded haunch/shoulder bevels and gentle inter-segment waists.
    SweepPart trunk;
    {
        trunk.region = kRegionTrunk;
        trunk.sides = 20;
        trunk.bone0 = 0;
        trunk.bone1 = 0;
        trunk.ref_len = max_girth * 0.5F;
        trunk.rings.reserve(static_cast<std::size_t>(trunk_rings));

        const auto add_trunk_ring = [&](float x, float r_base, float arch) {
            trunk.rings.push_back({x, cy + arch, 0.0F, r_base * 1.03F, r_base * 0.94F});
        };

        const float r_rear_mid = 0.50F * rear_girth;
        const float rear_mid_x = mid[static_cast<std::size_t>(seg_count - 1)];
        // Rounded rump cap -> haunch shoulder.
        add_trunk_ring(rear, 0.16F * rear_girth, -0.02F * rear_girth);
        add_trunk_ring(rear + 0.28F * (rear_mid_x - rear), 0.37F * rear_girth, 0.0F);
        add_trunk_ring(rear + 0.65F * (rear_mid_x - rear), 0.47F * rear_girth, 0.015F * rear_girth);

        for (int i = seg_count - 1; i >= 0; --i) {
            const float gi = segs[static_cast<std::size_t>(i)].girth;
            const float xi = mid[static_cast<std::size_t>(i)];
            // Segment midline at the developed diameter (the physical trunk cylinder).
            trunk.rings.push_back({xi, cy, 0.0F, 0.5F * gi, 0.5F * gi});
            if (i > 0) {
                const float g_next = segs[static_cast<std::size_t>(i - 1)].girth;
                const float x_next = mid[static_cast<std::size_t>(i - 1)];
                const float g_avg = 0.5F * (gi + g_next);
                // Smooth organic inter-segment bridge/waist.
                add_trunk_ring(0.5F * (xi + x_next), 0.455F * g_avg, 0.012F * g_avg);
            }
        }

        const float front_mid_x = mid[0];
        // Rounded chest/shoulder -> anterior collar.
        add_trunk_ring(front_mid_x + 0.35F * (front - front_mid_x), 0.47F * front_girth, 0.018F * front_girth);
        add_trunk_ring(front_mid_x + 0.72F * (front - front_mid_x), 0.38F * front_girth, 0.005F * front_girth);
        add_trunk_ring(front, 0.22F * front_girth, 0.0F);
        (void)r_rear_mid;
        append_part(trunk, g);
    }

    // 2. Sculpted neck (optional, 4 smooth rings x 16 sides).
    if (has_neck) {
        SweepPart neck_part;
        neck_part.region = kRegionNeck;
        neck_part.sides = 16;
        neck_part.bone0 = 1;
        neck_part.bone1 = 1;
        neck_part.ref_len = 0.5F * neck_d;
        const float x0 = front - 0.25F * head_r;
        const float x1 = face + 0.25F * head_r;
        for (int k = 0; k < 4; ++k) {
            const float t = static_cast<float>(k) / 3.0F;
            const float st = t * t * (3.0F - 2.0F * t);
            const float x = x0 + (x1 - x0) * t;
            const float y = cy + (hy - cy) * st;
            neck_part.rings.push_back({x, y, 0.0F, 0.5F * neck_d, 0.5F * neck_d});
        }
        append_part(neck_part, g);
    }

    // 3. Sculpted tail (optional, 5 smooth rings x 14 sides).
    if (has_tail) {
        SweepPart tail_part;
        tail_part.region = kRegionTail;
        tail_part.sides = 14;
        tail_part.bone0 = 2;
        tail_part.bone1 = 2;
        tail_part.ref_len = 0.28F * rear_girth;
        const float tip_y = cy - 0.20F * std::min(tail, cy);
        tail_part.rings = {
            {rear - tail, tip_y, 0.0F, 0.018F * head_r, 0.018F * head_r},
            {rear - 0.75F * tail, cy - 0.09F * std::min(tail, cy), 0.0F, 0.11F * head_r, 0.10F * head_r},
            {rear - 0.50F * tail, cy - 0.02F * std::min(tail, cy), 0.0F, 0.19F * head_r, 0.18F * head_r},
            {rear - 0.20F * tail, cy, 0.0F, 0.24F * rear_girth, 0.22F * rear_girth},
            {rear + 0.06F * rear_len, cy, 0.0F, 0.28F * rear_girth, 0.25F * rear_girth},
        };
        append_part(tail_part, g);
    }

    // 4. Sculpted head (upper cranium, brow & snout; 6 smooth rings x 20 sides).
    {
        SweepPart head;
        head.region = kRegionHead;
        head.sides = 20;
        head.bone0 = 1;
        head.bone1 = 1;
        head.ref_len = head_r;
        const float snout_w = (0.28F + 0.30F * mouth_clamped) * head_r;
        head.rings = {
            {face - 0.08F * head_r, hy, 0.0F, 0.31F * head_r, 0.50F * head_r},
            {face + 0.26F * head_r, hy + 0.02F * head_r, 0.0F, 0.72F * head_r, 0.88F * head_r},
            {face + 0.62F * head_r, hy, 0.0F, 0.85F * head_r, head_r},
            {face + 1.15F * head_r, hy + 0.12F * head_r, 0.0F, 0.57F * head_r, 0.83F * head_r},
            {face + 1.62F * head_r, hy + 0.16F * head_r, 0.0F, 0.33F * head_r, 0.5F * (0.83F * head_r + snout_w)},
            {face + 2.00F * head_r, hy + 0.18F * head_r, 0.0F, 0.16F * head_r, snout_w},
        };
        append_part(head, g);
    }

    // 5. Sculpted lower jaw (preserving the analytical ~9 mm jaw cleft; 4 rings x 16 sides).
    {
        SweepPart jaw;
        jaw.region = kRegionJaw;
        jaw.sides = 16;
        jaw.bone0 = 1;
        jaw.bone1 = 1;
        jaw.fixed_anchor = true;
        jaw.anchor_point = Vector3(face + 0.63F * head_r, hy - 0.42F * head_r, 0.0F);
        jaw.ref_len = 0.78F * head_r;
        const float mid_w = (0.34F + 0.30F * mouth_clamped) * head_r;
        jaw.rings = {
            {face + 0.63F * head_r, hy - 0.42F * head_r, 0.0F, 0.32F * head_r, 0.78F * head_r},
            {face + 1.09F * head_r, hy - 0.40F * head_r, 0.0F, 0.23F * head_r, 0.5F * (0.78F * head_r + mid_w)},
            {face + 1.55F * head_r, hy - 0.37F * head_r, 0.0F, 0.15F * head_r, mid_w},
            {face + 1.96F * head_r, hy - 0.32F * head_r, 0.0F, 0.10F * head_r, 0.38F * head_r},
        };
        append_part(jaw, g);
    }

    // 6. Bilateral smooth glossy eyes (7 rings x 16 sides).
    for (float sign : {-1.0F, 1.0F}) {
        const float ex = face + 0.85F * head_r;
        const float ey = hy + 0.30F * head_r;
        const float ez = sign * 0.85F * head_r;
        const float er = 0.20F * head_r;
        SweepPart eye;
        eye.region = kRegionEye;
        eye.sides = 16;
        eye.bone0 = 1;
        eye.bone1 = 1;
        eye.fixed_anchor = true;
        eye.anchor_point = Vector3(ex, ey, ez);
        eye.ref_len = er;
        static constexpr std::array<std::pair<float, float>, 7> kSphereProfile{{
            {-0.96F, 0.280F},
            {-0.75F, 0.661F},
            {-0.40F, 0.917F},
            {0.00F, 1.000F},
            {0.40F, 0.917F},
            {0.75F, 0.661F},
            {0.96F, 0.280F},
        }};
        for (const auto& [u, v] : kSphereProfile) {
            eye.rings.push_back({ex + u * er, ey, ez, v * er, v * er});
        }
        append_part(eye, g);
    }

    // 7 & 8. Conformal overlapping dorsal scutes & mirrored legs (7 rings x 12 sides).
    std::array<Vector3, kMaxPivots>& bone_pivots = g.bone_pivots;
    std::array<Vector3, kMaxFeet>& feet = g.feet;
    // Scutes stay off the rounded rump and collar caps, where the trunk closes over its axis.
    const float plate_x_min = rear + 0.15F * (mid[static_cast<std::size_t>(seg_count - 1)] - rear);
    const float plate_x_max = front - 0.15F * (front - mid[0]);
    bone_pivots[0] = Vector3(0.0F, cy, 0.0F);
    bone_pivots[1] = Vector3(face, hy, 0.0F);
    bone_pivots[2] = Vector3(rear, cy, 0.0F);

    int leg_index = 0;
    for (int i = 0; i < seg_count; ++i) {
        const SegmentPlan& seg = segs[static_cast<std::size_t>(i)];
        const float x = mid[static_cast<std::size_t>(i)];

        if (has_plates) {
            append_plate(trunk, seg, x, plate_x_min, plate_x_max, cy, armour_clamped, g);
        }

        if (!seg.legs) continue;

        // Folded sagittal leg as in develop(): hip over the foot on Y = 0, two equal links with the
        // knee forward by half the horizontal span.
        const float radius = seg.leg_thickness * 0.5F;
        const float root_y = hip;
        const float drop = hip;
        const float knee_y = 0.5F * hip;
        const float bend = knee_offset[static_cast<std::size_t>(i)];

        for (float sign : {-1.0F, 1.0F}) {
            if (leg_index >= kMaxFeet) break;
            const float z = sign * 0.29F * seg.girth;
            const float foot_z = z;
            const float mid_z = z;
            const float foot_y = 0.0F;

            bone_pivots[static_cast<std::size_t>(3 + 2 * leg_index)] = Vector3(x, root_y, z);
            bone_pivots[static_cast<std::size_t>(4 + 2 * leg_index)] = Vector3(x + bend, knee_y, mid_z);
            feet[static_cast<std::size_t>(leg_index)] = Vector3(x, foot_y, foot_z);

            SweepPart leg;
            leg.region = kRegionLeg;
            leg.sides = 12;
            leg.bone0 = static_cast<std::uint8_t>(3 + 2 * leg_index);
            leg.bone1 = static_cast<std::uint8_t>(4 + 2 * leg_index);
            leg.knee_y = knee_y;
            leg.root_y = root_y;
            leg.drop = drop;
            leg.ref_len = radius;
            leg.is_leg = true;
            leg.rings = {
                {foot_y, -x, foot_z, radius * 0.95F, radius * 0.70F},
                {foot_y + 0.09F * drop, -x, foot_z, radius * 0.62F, radius * 0.60F},
                {foot_y + 0.29F * drop, -x - 0.58F * bend, z, radius * 0.66F, radius * 0.66F},
                {knee_y, -x - bend, mid_z, radius * 0.72F, radius * 0.74F},
                {root_y - 0.31F * drop, -x - 0.62F * bend, z, radius * 0.88F, radius * 0.88F},
                {root_y - 0.14F * drop, -x - 0.28F * bend, z, radius * 1.02F, radius * 1.00F},
                {cy - 0.22F * seg.girth, -x, z, radius * 1.05F, radius * 1.02F},
            };
            append_part(leg, g);
            ++leg_index;
        }
    }

    g.com = com;
    g.front = front;
    g.cy = cy;
    g.face = face;
    g.hy = hy;
    g.head_r = head_r;
    g.trunk_length = trunk_length;
    g.neck = neck;
    g.tail = tail;
    g.max_girth = max_girth;
    g.armour = armour_clamped;
    g.leg_count = leg_index;
    g.leg_pairs = leg_pairs;
    g.seg_count = seg_count;
    return true;
}

}  // namespace

void CreaturePlanMeshBaker::_bind_methods() {
    using godot::D_METHOD;
    godot::ClassDB::bind_method(D_METHOD("bake_plan", "rows", "offset"), &CreaturePlanMeshBaker::bake_plan, DEFVAL(0));
}

godot::Dictionary CreaturePlanMeshBaker::bake_plan(const godot::PackedFloat32Array& rows, int offset) const {
    const auto start = std::chrono::steady_clock::now();
    godot::Dictionary out;
    out["ok"] = false;

    if (offset < 0 || offset + kPlanStrideMin > rows.size()) {
        return out;
    }
    PlanGeometry g;
    if (!build_plan_geometry(rows.ptr() + offset, g)) {
        return out;
    }
    const std::vector<Vector3>& pos = g.pos;
    const std::vector<Vector3>& nrm = g.nrm;
    const std::vector<float>& anchor = g.anchor;
    const std::vector<std::uint8_t>& skin = g.skin;
    const std::vector<float>& ref_cavity = g.ref_cavity;
    const std::vector<std::int32_t>& indices = g.indices;
    const std::array<Vector3, kMaxPivots>& bone_pivots = g.bone_pivots;
    const std::array<Vector3, kMaxFeet>& feet = g.feet;
    const float face = g.face;
    const float hy = g.hy;
    const float head_r = g.head_r;
    const float front = g.front;
    const float cy = g.cy;
    const float com = g.com;
    const int leg_index = g.leg_count;
    const int leg_pairs = g.leg_pairs;
    const int seg_count = g.seg_count;
    const float armour_clamped = g.armour;
    const float trunk_length = g.trunk_length;
    const float neck = g.neck;
    const float tail = g.tail;
    const float max_girth = g.max_girth;

    Vector3 min_p(std::numeric_limits<float>::infinity(),
                  std::numeric_limits<float>::infinity(),
                  std::numeric_limits<float>::infinity());
    Vector3 max_p(-std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity());
    for (const Vector3& p : pos) {
        min_p.x = std::min(min_p.x, p.x);
        min_p.y = std::min(min_p.y, p.y);
        min_p.z = std::min(min_p.z, p.z);
        max_p.x = std::max(max_p.x, p.x);
        max_p.y = std::max(max_p.y, p.y);
        max_p.z = std::max(max_p.z, p.z);
    }

    const std::int64_t v_count = static_cast<std::int64_t>(pos.size());
    const std::int64_t i_count = static_cast<std::int64_t>(indices.size());

    godot::PackedVector3Array g_pos;
    godot::PackedVector3Array g_nrm;
    godot::PackedColorArray g_col;
    godot::PackedFloat32Array g_custom0;
    godot::PackedByteArray g_custom1;
    godot::PackedFloat32Array g_custom2;
    godot::PackedInt32Array g_idx;

    g_pos.resize(v_count);
    g_nrm.resize(v_count);
    g_col.resize(v_count);
    g_custom0.resize(v_count * 3);
    g_custom1.resize(v_count * 4);
    g_custom2.resize(v_count * 2);
    g_idx.resize(i_count);

    Vector3* pos_w = g_pos.ptrw();
    Vector3* nrm_w = g_nrm.ptrw();
    godot::Color* col_w = g_col.ptrw();
    for (std::int64_t i = 0; i < v_count; ++i) {
        pos_w[i] = pos[static_cast<std::size_t>(i)];
        nrm_w[i] = nrm[static_cast<std::size_t>(i)];
        col_w[i] = godot::Color(1.0F, 1.0F, 1.0F, 1.0F);
    }
    std::copy(anchor.begin(), anchor.end(), g_custom0.ptrw());
    std::copy(skin.begin(), skin.end(), g_custom1.ptrw());
    std::copy(ref_cavity.begin(), ref_cavity.end(), g_custom2.ptrw());
    std::copy(indices.begin(), indices.end(), g_idx.ptrw());

    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = g_pos;
    arrays[godot::Mesh::ARRAY_NORMAL] = g_nrm;
    arrays[godot::Mesh::ARRAY_COLOR] = g_col;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = g_custom0;
    arrays[godot::Mesh::ARRAY_CUSTOM1] = g_custom1;
    arrays[godot::Mesh::ARRAY_CUSTOM2] = g_custom2;
    arrays[godot::Mesh::ARRAY_INDEX] = g_idx;

    const std::uint64_t format_flags =
        (static_cast<std::uint64_t>(godot::Mesh::ARRAY_CUSTOM_RGB_FLOAT)
         << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT) |
        (static_cast<std::uint64_t>(godot::Mesh::ARRAY_CUSTOM_RGBA8_UNORM)
         << godot::Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT) |
        (static_cast<std::uint64_t>(godot::Mesh::ARRAY_CUSTOM_RG_FLOAT)
         << godot::Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT);

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES,
                                  arrays,
                                  godot::Array(),
                                  godot::Dictionary(),
                                  godot::BitField<godot::Mesh::ArrayFormat>(format_flags));

    godot::PackedVector3Array g_pivots;
    g_pivots.resize(kMaxPivots);
    for (int i = 0; i < kMaxPivots; ++i) {
        g_pivots.set(i, bone_pivots[static_cast<std::size_t>(i)]);
    }
    godot::PackedVector3Array g_feet;
    g_feet.resize(kMaxFeet);
    for (int i = 0; i < kMaxFeet; ++i) {
        g_feet.set(i, feet[static_cast<std::size_t>(i)]);
    }

    const float dev_length = std::max(1e-4F, trunk_length + 0.8F * neck + 2.0F * head_r + tail);
    const float dev_height = std::max(1e-4F, max_p.y - std::min(0.0F, min_p.y));
    const float dev_width = std::max(1e-4F, max_girth);
    const Vector3 developed_dims(dev_length, dev_height, dev_width);
    const Vector2 rest_x_bounds(min_p.x, max_p.x);

    const Vector3 half_ext = (max_p - min_p) * 0.5F;
    const Vector3 pad = Vector3(std::max(0.35F, half_ext.x * 2.5F),
                                std::max(0.35F, half_ext.y * 2.5F),
                                std::max(0.35F, half_ext.z * 2.5F));
    const Vector3 box_min(min_p.x - pad.x, std::min(min_p.y, 0.0F) - 0.15F, min_p.z - pad.z);
    const Vector3 box_max(max_p.x + pad.x, max_p.y + pad.y, max_p.z + pad.z);
    mesh->set_custom_aabb(godot::AABB(box_min, box_max - box_min));

    mesh->set_meta("plan_mesh", true);
    mesh->set_meta("bone_pivots", g_pivots);
    mesh->set_meta("feet", g_feet);
    mesh->set_meta("head_pivot", Vector3(face, hy, 0.0F));
    // Physics mouth point: the head sphere's front at the resting mouth height.
    mesh->set_meta("mouth_tip", Vector3(face + 2.0F * head_r, hy, 0.0F));
    mesh->set_meta("rest_com_x", com);
    // Neck base on the trunk axis: the head and neck turn about it (equals the head pivot when neckless).
    mesh->set_meta("neck_root", Vector3(front, cy, 0.0F));
    mesh->set_meta("leg_count", leg_index);
    mesh->set_meta("leg_pairs", leg_pairs);
    mesh->set_meta("segment_count", seg_count);
    mesh->set_meta("developed_dims", developed_dims);
    mesh->set_meta("rest_x_bounds", rest_x_bounds);
    mesh->set_meta("armour_gene", armour_clamped);

    const std::int64_t buffer_bytes = v_count * 48 + i_count * 4;
    const double bake_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

    out["ok"] = true;
    out["mesh"] = mesh;
    out["vertices"] = v_count;
    out["triangles"] = i_count / 3;
    out["buffer_bytes"] = buffer_bytes;
    out["bake_ms"] = bake_ms;
    out["leg_count"] = leg_index;
    out["leg_pairs"] = leg_pairs;
    out["developed_dims"] = developed_dims;
    out["rest_x_bounds"] = rest_x_bounds;
    out["mouth_tip"] = Vector3(face + 2.0F * head_r, hy, 0.0F);
    out["neck_root"] = Vector3(front, cy, 0.0F);
    out["rest_com_x"] = com;
    return out;
}

}  // namespace evolution::godot_extension
