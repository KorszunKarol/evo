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
    int sides{12};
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

void append_part(const SweepPart& part,
                 std::vector<Vector3>& out_pos,
                 std::vector<Vector3>& out_nrm,
                 std::vector<float>& out_anchor,
                 std::vector<std::uint8_t>& out_skin,
                 std::vector<float>& out_ref_cavity,
                 std::vector<std::int32_t>& out_idx) {
    const int n_rings = static_cast<int>(part.rings.size());
    const int sides = part.sides;
    if (n_rings < 2 || sides < 3) return;

    const int local_v_count = n_rings * sides + 2;
    const int base_v = static_cast<int>(out_pos.size());

    std::vector<Vector3> local_pos(static_cast<std::size_t>(local_v_count));
    std::vector<Vector3> local_world(static_cast<std::size_t>(local_v_count));
    std::vector<float> local_axial(static_cast<std::size_t>(local_v_count));

    const float two_pi = 2.0F * std::numbers::pi_v<float>;
    std::vector<float> cos_t(static_cast<std::size_t>(sides));
    std::vector<float> sin_t(static_cast<std::size_t>(sides));
    for (int s = 0; s < sides; ++s) {
        const float theta = two_pi * static_cast<float>(s) / static_cast<float>(sides);
        cos_t[static_cast<std::size_t>(s)] = std::cos(theta);
        sin_t[static_cast<std::size_t>(s)] = std::sin(theta);
    }

    for (int r = 0; r < n_rings; ++r) {
        const Ring& ring = part.rings[static_cast<std::size_t>(r)];
        for (int s = 0; s < sides; ++s) {
            const int idx = r * sides + s;
            const float a = ring.axial;
            const float b = ring.c1 + ring.r1 * cos_t[static_cast<std::size_t>(s)];
            const float c = ring.c2 + ring.r2 * sin_t[static_cast<std::size_t>(s)];
            local_pos[static_cast<std::size_t>(idx)] = Vector3(a, b, c);
            local_world[static_cast<std::size_t>(idx)] = sweep_to_world(part, a, b, c);
            local_axial[static_cast<std::size_t>(idx)] = a;
        }
    }
    // End caps: start cap at n_rings * sides, end cap at n_rings * sides + 1.
    const int cap0 = n_rings * sides;
    const int cap1 = n_rings * sides + 1;
    local_pos[static_cast<std::size_t>(cap0)] = Vector3(part.rings.front().axial, part.rings.front().c1, part.rings.front().c2);
    local_world[static_cast<std::size_t>(cap0)] = sweep_to_world(part, part.rings.front().axial, part.rings.front().c1, part.rings.front().c2);
    local_axial[static_cast<std::size_t>(cap0)] = part.rings.front().axial;

    local_pos[static_cast<std::size_t>(cap1)] = Vector3(part.rings.back().axial, part.rings.back().c1, part.rings.back().c2);
    local_world[static_cast<std::size_t>(cap1)] = sweep_to_world(part, part.rings.back().axial, part.rings.back().c1, part.rings.back().c2);
    local_axial[static_cast<std::size_t>(cap1)] = part.rings.back().axial;

    // Build CCW local triangles (same topology as mesh_proto.py), accumulate area-weighted smooth normals,
    // and emit Godot CW front-face indices (k, j, i).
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
    for (const auto& t : tris) {
        const Vector3& p0 = local_world[static_cast<std::size_t>(t[0])];
        const Vector3& p1 = local_world[static_cast<std::size_t>(t[1])];
        const Vector3& p2 = local_world[static_cast<std::size_t>(t[2])];
        const Vector3 fn = (p1 - p0).cross(p2 - p0);
        normals[static_cast<std::size_t>(t[0])] += fn;
        normals[static_cast<std::size_t>(t[1])] += fn;
        normals[static_cast<std::size_t>(t[2])] += fn;
    }

    // Verify outward orientation via signed volume; flip normal/winding if inverted (leg axis swap preserves handedness).
    double signed_vol = 0.0;
    for (const auto& t : tris) {
        const Vector3& p0 = local_world[static_cast<std::size_t>(t[0])];
        const Vector3& p1 = local_world[static_cast<std::size_t>(t[1])];
        const Vector3& p2 = local_world[static_cast<std::size_t>(t[2])];
        signed_vol += static_cast<double>(p0.dot((p1 - p0).cross(p2 - p0)));
    }
    const bool flip = signed_vol < 0.0;

    float knee_blend_width = 0.02F;
    if (part.is_leg && part.rings.size() >= 3) {
        knee_blend_width = std::max(1e-4F, 2.0F * part.rings[2].r1);
    }

    for (int i = 0; i < local_v_count; ++i) {
        Vector3 n = flip ? -normals[static_cast<std::size_t>(i)] : normals[static_cast<std::size_t>(i)];
        const float len2 = n.length_squared();
        n = len2 > 1e-16F ? n / std::sqrt(len2) : Vector3(0.0F, 1.0F, 0.0F);
        const Vector3& wp = local_world[static_cast<std::size_t>(i)];
        const float ax = local_axial[static_cast<std::size_t>(i)];

        Vector3 anchor = part.anchor_point;
        if (!part.fixed_anchor) {
            const float c1 = interp_ring(part.rings, ax, &Ring::c1);
            const float c2 = interp_ring(part.rings, ax, &Ring::c2);
            anchor = sweep_to_world(part, ax, c1, c2);
        }

        std::uint8_t upper_w = 255;
        if (part.is_leg) {
            const float w = std::clamp(0.5F + (ax - part.knee_y) / knee_blend_width, 0.0F, 1.0F);
            upper_w = static_cast<std::uint8_t>(std::lround(w * 255.0F));
        }

        // Anatomical cavity visibility for realistic occlusion in recesses (sockets, jaw cleft, plate underside).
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

        out_pos.push_back(wp);
        out_nrm.push_back(n);
        out_anchor.push_back(anchor.x);
        out_anchor.push_back(anchor.y);
        out_anchor.push_back(anchor.z);
        out_skin.push_back(part.bone0);
        out_skin.push_back(part.bone1);
        out_skin.push_back(upper_w);
        out_skin.push_back(static_cast<std::uint8_t>(part.region));
        out_ref_cavity.push_back(part.ref_len);
        out_ref_cavity.push_back(cavity);
    }

    for (const auto& t : tris) {
        if (!flip) {
            // Godot uses clockwise front-face winding.
            out_idx.push_back(base_v + t[2]);
            out_idx.push_back(base_v + t[1]);
            out_idx.push_back(base_v + t[0]);
        } else {
            out_idx.push_back(base_v + t[0]);
            out_idx.push_back(base_v + t[1]);
            out_idx.push_back(base_v + t[2]);
        }
    }
}

}  // namespace

void CreaturePlanMeshBaker::_bind_methods() {
    using godot::D_METHOD;
    godot::ClassDB::bind_method(D_METHOD("bake_plan", "rows", "offset", "v2_mode"),
                                &CreaturePlanMeshBaker::bake_plan,
                                DEFVAL(0),
                                DEFVAL(false));
}

godot::Dictionary CreaturePlanMeshBaker::bake_plan(const godot::PackedFloat32Array& rows,
                                                   int offset,
                                                   bool v2_mode) const {
    const auto start = std::chrono::steady_clock::now();
    godot::Dictionary out;
    out["ok"] = false;

    if (offset < 0 || offset + kPlanStrideMin > rows.size()) {
        return out;
    }
    const float* row = rows.ptr() + offset;

    const float raw_count = row[33];
    const float raw_pairs = row[34];
    if (!std::isfinite(raw_count) || !std::isfinite(raw_pairs)) {
        return out;
    }
    const int seg_count = static_cast<int>(std::lround(raw_count));
    const int leg_pairs = static_cast<int>(std::lround(raw_pairs));
    if (seg_count < 1 || seg_count > kMaxSegments || leg_pairs < 0 || leg_pairs > kMaxSegments) {
        return out;
    }

    const float hip = row[35];
    const float neck = row[36];
    const float tail = row[37];
    const float armour = row[38];
    const float mouth = row[39];
    if (!is_finite_nonneg(hip) || !is_finite_nonneg(neck) || !is_finite_nonneg(tail) ||
        !is_finite_nonneg(armour) || !std::isfinite(mouth)) {
        return out;
    }
    const float mouth_clamped = std::clamp(mouth, 0.0F, 1.0F);
    const float armour_clamped = std::clamp(armour, 0.0F, 1.0F);

    std::array<SegmentPlan, kMaxSegments> segs{};
    int active_leg_flags = 0;
    float trunk_length = 0.0F;
    float max_girth = 0.0F;
    for (int i = 0; i < seg_count; ++i) {
        const float* b = row + 40 + 5 * i;
        SegmentPlan& s = segs[static_cast<std::size_t>(i)];
        s.length = b[0];
        s.girth = b[1];
        s.leg_length = b[2];
        s.leg_thickness = b[3];
        s.legs = std::isfinite(b[4]) && b[4] > 0.5F;
        if (!is_finite_pos(s.length) || !is_finite_pos(s.girth)) {
            return out;
        }
        if (s.legs) {
            if (!is_finite_pos(s.leg_length) || !is_finite_pos(s.leg_thickness)) {
                return out;
            }
            ++active_leg_flags;
        }
        trunk_length += s.length;
        max_girth = std::max(max_girth, s.girth);
    }
    if (active_leg_flags != leg_pairs) {
        return out;
    }

    const float front_girth = segs[0].girth;
    const float rear_girth = segs[static_cast<std::size_t>(seg_count - 1)].girth;
    const float rear_len = segs[static_cast<std::size_t>(seg_count - 1)].length;
    const float front = (trunk_length + 0.6F * tail - 0.7F * neck - 0.7F * front_girth) * 0.5F;
    const float rear = front - trunk_length;
    const float cy = hip + max_girth * 0.5F;

    std::array<float, kMaxSegments> mid{};
    float cursor = front;
    for (int i = 0; i < seg_count; ++i) {
        cursor -= segs[static_cast<std::size_t>(i)].length;
        mid[static_cast<std::size_t>(i)] = cursor + segs[static_cast<std::size_t>(i)].length * 0.5F;
    }

    const float head_r = 0.35F * front_girth;
    const float face = front + 0.7F * neck;
    const float hy = cy + 0.6F * neck;

    const bool has_neck = neck > 1e-4F;
    const bool has_tail = tail > 1e-4F;
    const bool has_plates = armour_clamped > 1e-4F || v2_mode;
    const int plate_count = has_plates ? seg_count : 0;

    // Exact vertex & triangle reservation matching mesh_proto.py.
    const std::size_t est_v = static_cast<std::size_t>(
        262 + 16 * seg_count + 104 * leg_pairs + 26 * plate_count + (has_neck ? 26 : 0) + (has_tail ? 38 : 0));
    const std::size_t est_i = static_cast<std::size_t>(
        3 * (504 + 32 * seg_count + 200 * leg_pairs + 48 * plate_count + (has_neck ? 48 : 0) + (has_tail ? 72 : 0)));

    std::vector<Vector3> pos;
    std::vector<Vector3> nrm;
    std::vector<float> anchor;
    std::vector<std::uint8_t> skin;
    std::vector<float> ref_cavity;
    std::vector<std::int32_t> indices;
    pos.reserve(est_v);
    nrm.reserve(est_v);
    anchor.reserve(est_v * 3);
    skin.reserve(est_v * 4);
    ref_cavity.reserve(est_v * 2);
    indices.reserve(est_i);

    // 1. Trunk (rear -> front).
    {
        SweepPart trunk;
        trunk.region = kRegionTrunk;
        trunk.sides = 16;
        trunk.bone0 = 0;
        trunk.bone1 = 0;
        trunk.ref_len = max_girth * 0.5F;
        trunk.rings.reserve(static_cast<std::size_t>(seg_count + 2));
        trunk.rings.push_back({rear, cy, 0.0F, 0.30F * rear_girth, 0.30F * rear_girth});
        for (int i = seg_count - 1; i >= 0; --i) {
            const float g = segs[static_cast<std::size_t>(i)].girth;
            trunk.rings.push_back({mid[static_cast<std::size_t>(i)], cy, 0.0F, g * 0.5F, g * 0.5F});
        }
        trunk.rings.push_back({front, cy, 0.0F, 0.32F * front_girth, 0.32F * front_girth});
        append_part(trunk, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 2. Neck (optional).
    if (has_neck) {
        SweepPart neck_part;
        neck_part.region = kRegionNeck;
        neck_part.sides = 12;
        neck_part.bone0 = 1;
        neck_part.bone1 = 1;
        neck_part.ref_len = 0.8F * head_r;
        neck_part.rings = {
            {front - 0.25F * head_r, cy, 0.0F, 0.8F * head_r, 0.8F * head_r},
            {face + 0.25F * head_r, hy, 0.0F, 0.7F * head_r, 0.7F * head_r},
        };
        append_part(neck_part, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 3. Tail (optional).
    if (has_tail) {
        SweepPart tail_part;
        tail_part.region = kRegionTail;
        tail_part.sides = 12;
        tail_part.bone0 = 2;
        tail_part.bone1 = 2;
        tail_part.ref_len = 0.28F * rear_girth;
        tail_part.rings = {
            {rear - 0.6F * tail, cy - 0.20F * std::min(tail, cy), 0.0F, 0.012F * head_r, 0.012F * head_r},
            {rear - 0.3F * tail, cy, 0.0F, 0.18F * head_r, 0.17F * head_r},
            {rear + 0.06F * rear_len, cy, 0.0F, 0.28F * rear_girth, 0.25F * rear_girth},
        };
        append_part(tail_part, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 4. Head (upper cranium & snout).
    {
        SweepPart head;
        head.region = kRegionHead;
        head.sides = 16;
        head.bone0 = 1;
        head.bone1 = 1;
        head.ref_len = head_r;
        head.rings = {
            {face - 0.08F * head_r, hy, 0.0F, 0.31F * head_r, 0.50F * head_r},
            {face + 0.62F * head_r, hy, 0.0F, 0.85F * head_r, head_r},
            {face + 1.15F * head_r, hy + 0.12F * head_r, 0.0F, 0.57F * head_r, 0.83F * head_r},
            {face + 2.00F * head_r, hy + 0.18F * head_r, 0.0F, 0.16F * head_r, (0.28F + 0.30F * mouth_clamped) * head_r},
        };
        append_part(head, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 5. Lower jaw (preserving the analytical ~9 mm cleft behind the snout).
    {
        SweepPart jaw;
        jaw.region = kRegionJaw;
        jaw.sides = 12;
        jaw.bone0 = 1;
        jaw.bone1 = 1;
        jaw.fixed_anchor = true;
        jaw.anchor_point = Vector3(face + 0.63F * head_r, hy - 0.42F * head_r, 0.0F);
        jaw.ref_len = 0.78F * head_r;
        jaw.rings = {
            {face + 0.63F * head_r, hy - 0.42F * head_r, 0.0F, 0.32F * head_r, 0.78F * head_r},
            {face + 1.55F * head_r, hy - 0.37F * head_r, 0.0F, 0.15F * head_r, (0.34F + 0.30F * mouth_clamped) * head_r},
            {face + 1.96F * head_r, hy - 0.32F * head_r, 0.0F, 0.10F * head_r, 0.38F * head_r},
        };
        append_part(jaw, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 6. Bilateral eyes seated against the head.
    for (float sign : {-1.0F, 1.0F}) {
        const float ex = face + 0.85F * head_r;
        const float ey = hy + 0.30F * head_r;
        const float ez = sign * 0.85F * head_r;
        const float er = 0.20F * head_r;
        SweepPart eye;
        eye.region = kRegionEye;
        eye.sides = 12;
        eye.bone0 = 1;
        eye.bone1 = 1;
        eye.fixed_anchor = true;
        eye.anchor_point = Vector3(ex, ey, ez);
        eye.ref_len = er;
        eye.rings = {
            {ex - 0.98F * er, ey, ez, 0.200F * er, 0.200F * er},
            {ex - 0.70F * er, ey, ez, 0.714F * er, 0.714F * er},
            {ex, ey, ez, er, er},
            {ex + 0.70F * er, ey, ez, 0.714F * er, 0.714F * er},
            {ex + 0.98F * er, ey, ez, 0.200F * er, 0.200F * er},
        };
        append_part(eye, pos, nrm, anchor, skin, ref_cavity, indices);
    }

    // 7 & 8. Segment-local overlapping armour scutes & mirrored leg pairs.
    std::array<Vector3, kMaxPivots> bone_pivots{};
    std::array<Vector3, kMaxFeet> feet{};
    bone_pivots[0] = Vector3(0.0F, cy, 0.0F);
    bone_pivots[1] = Vector3(face, hy, 0.0F);
    bone_pivots[2] = Vector3(rear, cy, 0.0F);

    int leg_index = 0;
    for (int i = 0; i < seg_count; ++i) {
        const SegmentPlan& seg = segs[static_cast<std::size_t>(i)];
        const float x = mid[static_cast<std::size_t>(i)];

        if (has_plates) {
            const float crown_h = (0.08F + 0.04F * armour_clamped) * seg.girth;
            SweepPart plate;
            plate.region = kRegionPlate;
            plate.sides = 8;
            plate.bone0 = 0;
            plate.bone1 = 0;
            plate.fixed_anchor = true;
            // Dorsal trunk skin anchor directly beneath the scute crown so V2 shell thickness lifts cleanly.
            plate.anchor_point = Vector3(x, cy + 0.42F * seg.girth, 0.0F);
            plate.ref_len = crown_h;
            plate.rings = {
                {x - 0.46F * seg.length, cy + 0.36F * seg.girth, 0.0F, 0.06F * seg.girth, 0.22F * seg.girth},
                {x - 0.10F * seg.length, cy + 0.42F * seg.girth, 0.0F, crown_h, 0.32F * seg.girth},
                {x + 0.43F * seg.length, cy + 0.38F * seg.girth, 0.0F, 0.05F * seg.girth, 0.26F * seg.girth},
            };
            append_part(plate, pos, nrm, anchor, skin, ref_cavity, indices);
        }

        if (!seg.legs) continue;

        const float radius = seg.leg_thickness * 0.5F;
        const float root_y = hip;
        const float drop = std::min(root_y, 0.9F * seg.leg_length);
        const float knee_y = root_y - 0.5F * drop;
        const float splay = (leg_pairs == 1 ? 0.1F : 0.3F) * seg.leg_length;
        const float bend_sq = std::max(0.0F, seg.leg_length * seg.leg_length - drop * drop - splay * splay);
        const float bend = 0.5F * std::sqrt(bend_sq);

        for (float sign : {-1.0F, 1.0F}) {
            if (leg_index >= kMaxFeet) break;
            const float z = sign * 0.29F * seg.girth;
            const float foot_z = z + sign * splay;
            const float mid_z = 0.5F * (foot_z + z);
            const float foot_y = root_y - drop;

            bone_pivots[static_cast<std::size_t>(3 + 2 * leg_index)] = Vector3(x, root_y, z);
            bone_pivots[static_cast<std::size_t>(4 + 2 * leg_index)] = Vector3(x + bend, knee_y, mid_z);
            feet[static_cast<std::size_t>(leg_index)] = Vector3(x, foot_y, foot_z);

            SweepPart leg;
            leg.region = kRegionLeg;
            leg.sides = 10;
            leg.bone0 = static_cast<std::uint8_t>(3 + 2 * leg_index);
            leg.bone1 = static_cast<std::uint8_t>(4 + 2 * leg_index);
            leg.knee_y = knee_y;
            leg.root_y = root_y;
            leg.drop = drop;
            leg.ref_len = radius;
            leg.is_leg = true;
            leg.rings = {
                {foot_y, -x, foot_z, radius * 0.95F, radius * 0.68F},
                {foot_y + 0.10F * drop, -x, foot_z, radius * 0.62F, radius * 0.60F},
                {knee_y, -x - bend, mid_z, radius * 0.70F, radius * 0.73F},
                {root_y - 0.19F * drop, -x - 0.4F * bend, 0.8F * z + 0.2F * foot_z, radius, radius},
                {cy - 0.24F * seg.girth, -x, z, radius, radius},
            };
            append_part(leg, pos, nrm, anchor, skin, ref_cavity, indices);
            ++leg_index;
        }
    }

    // Compute exact rest bounds for RawOptics stripe normalization and conservative culling AABB.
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
    godot::PackedFloat32Array g_custom0;  // RGB_FLOAT: anchor xyz (12 bytes/vtx)
    godot::PackedByteArray g_custom1;     // RGBA8_UNORM: bone0, bone1, upper_w, region (4 bytes/vtx)
    godot::PackedFloat32Array g_custom2;  // RG_FLOAT: ref_len, cavity (8 bytes/vtx)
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

    const float dev_length = std::max(1e-4F, trunk_length + 0.7F * front_girth + 0.7F * neck + 0.6F * tail);
    const float dev_height = std::max(1e-4F, max_p.y - std::min(0.0F, min_p.y));
    const float dev_width = std::max(1e-4F, max_girth);
    const Vector3 developed_dims(dev_length, dev_height, dev_width);
    const Vector2 rest_x_bounds(min_p.x, max_p.x);

    // Conservative culling bound covering live envelope growth (up to 3x), V2 organs, and gait swing.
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
    mesh->set_meta("leg_count", leg_index);
    mesh->set_meta("leg_pairs", leg_pairs);
    mesh->set_meta("segment_count", seg_count);
    mesh->set_meta("developed_dims", developed_dims);
    mesh->set_meta("rest_x_bounds", rest_x_bounds);
    mesh->set_meta("armour_gene", armour_clamped);
    mesh->set_meta("v2_mode", v2_mode);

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
    return out;
}

}  // namespace evolution::godot_extension
