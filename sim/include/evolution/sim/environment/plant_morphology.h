#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <limits>
#include <type_traits>

namespace evolution::sim {

/// Versioned per-plant render row (analysis/flora_biomes_v2/findings.md, "Product replacement
/// contract"): 24 IEEE binary32 values, uploaded as six RGBA32F texels per stable row. Field order
/// is the texel layout and is locked; append a new version instead of reordering.
struct PlantMorphology {
    float height, crown_radius, browse_floor, leaf_low_m2;          // texel 0
    float leaf_high_m2, lean_x, lean_z, junction_height;            // texel 1
    float stem_radius, stem_spacing, clearance, tip_span;           // texel 2
    float fruit_radius, fruit_height, thorn_density, toxin_n;       // texel 3
    float leaf_r, leaf_g, leaf_b, leaf_trans_r;                     // texel 4
    float leaf_trans_g, leaf_trans_b, root_depth, fruit_count;      // texel 5
};
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
static_assert(sizeof(PlantMorphology) == 96 && alignof(PlantMorphology) == 4);
static_assert(std::is_trivial_v<PlantMorphology> && std::is_standard_layout_v<PlantMorphology>);
static_assert(offsetof(PlantMorphology, leaf_high_m2) == 16 && offsetof(PlantMorphology, stem_radius) == 32 &&
              offsetof(PlantMorphology, fruit_radius) == 48 && offsetof(PlantMorphology, leaf_r) == 64 &&
              offsetof(PlantMorphology, leaf_trans_g) == 80 && offsetof(PlantMorphology, fruit_count) == 92);

using TraitTexels = std::array<std::array<float, 4>, 6>;
static_assert(sizeof(TraitTexels) == sizeof(PlantMorphology));

[[nodiscard]] constexpr TraitTexels trait_texels(const PlantMorphology& m) noexcept {
    return std::bit_cast<TraitTexels>(m);
}

/// FloraV3 render row (analysis/flora_v3_architecture/flora_v3.hpp): 44 binary32 values, eleven
/// RGBA32F texels per stable row, in metres, m^2, g/m^2 and linear RGB. Locked lane order.
struct PlantMorphologyV3 {
    float height, crown_radius, browse_floor, leaf_area;             // texel 0
    float stem_count, base_radius, tip_radius, stem_spread;          // texel 1
    float lma, dissection, blade_aspect, basal_fraction;             // texel 2
    float shade_disk_cells, meristem_height, thorn_density, ripe_count;  // texel 3
    float fruit_radius, fruit_height, fruit_r, fruit_g;              // texel 4
    float leaf_r, leaf_g, leaf_b, fruit_b;                           // texel 5
    float bark_r, bark_g, bark_b, moss_fraction;                     // texel 6
    float moss_r, moss_g, moss_b, trans_r;                           // texel 7
    float trans_g, trans_b, root_depth, leaf_0;                      // texel 8
    float leaf_1, leaf_2, leaf_3, leaf_4;                            // texel 9
    float leaf_5, leaf_6, anchor_dx, anchor_dz;                      // texel 10
};
static_assert(sizeof(PlantMorphologyV3) == 176 && alignof(PlantMorphologyV3) == 4);
static_assert(std::is_trivial_v<PlantMorphologyV3> && std::is_standard_layout_v<PlantMorphologyV3>);
static_assert(offsetof(PlantMorphologyV3, leaf_0) == 35 * sizeof(float) &&
              offsetof(PlantMorphologyV3, anchor_dz) == 43 * sizeof(float));

}  // namespace evolution::sim
