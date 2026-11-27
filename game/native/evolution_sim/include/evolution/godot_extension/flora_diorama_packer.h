#pragma once

// Native port of FloraDioramaRenderer.gd classify() + _place_instances(): growth-form choice per
// plant row and the per-(form, tile) MultiMesh instance buffers and AABBs. Godot-free so it can be
// checked bit for bit against the GDScript; arithmetic follows GDScript exactly (doubles for
// scalars, float32 for Vector3/Vector2 and packed-array storage).

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace evolution::godot_extension {

struct FloraDioramaPack {
    /// Per row: primary form | secondary form << 4 | primary share in 1/16ths << 8.
    std::vector<std::int32_t> choices;
    /// (form, tile x, tile z), ascending.
    std::vector<std::array<std::int32_t, 3>> keys;
    /// Instance range of key k is [offsets[k], offsets[k + 1]); 16 floats per instance.
    std::vector<std::uint32_t> offsets;
    std::vector<float> buffer;
    /// Per key: AABB position xyz, size xyz.
    std::vector<std::array<float, 6>> aabbs;

    // Reused scratch.
    struct Emission {
        std::int32_t row, form, tx, tz;
        float lo, hi;
    };
    std::vector<Emission> emissions;
    std::vector<std::array<float, 4>> seats;  // seat xyz, turn
    std::vector<std::uint32_t> order, bins;
};

/// `rows` holds 4 * texel_width floats per row (texel_width 6: PlantMorphology, 11:
/// PlantMorphologyV3); `positions` three per row. Returns false (and an empty pack) on a
/// malformed input.
bool pack_flora_diorama(const float* positions, std::size_t row_count, const float* rows, std::size_t row_floats_total,
                        int texel_width, double cell_metres, double tile_metres, int row_slots,
                        FloraDioramaPack& out);

}  // namespace evolution::godot_extension
