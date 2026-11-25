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

}  // namespace evolution::sim
