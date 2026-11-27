#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

namespace evolution::godot_extension {

/// Direct analytical metre-space mesh builder for expressed PlanGenes body plans.
/// Produces a compact indexed ArrayMesh (+X forward, +Y up, Z lateral, feet at Y=0)
/// with exact 35-pivot / 16-foot rig metadata and 48-byte semantic vertex attributes
/// (position, normal, anchor xyz, packed RGBA8 bone0/bone1/weight/region, ref_len/cavity).
class CreaturePlanMeshBaker : public godot::RefCounted {
    GDCLASS(CreaturePlanMeshBaker, godot::RefCounted)

public:
    /// Bakes one creature plan from a stride>=80 packed motion buffer starting at `offset`.
    /// When `v2_mode` is true, dorsal armour scute templates are allocated even for zero plan
    /// armour so the vertex shader can lift/collapse shells from live BiomechanicsV2 metres.
    [[nodiscard]] godot::Dictionary bake_plan(const godot::PackedFloat32Array& rows,
                                              int offset = 0,
                                              bool v2_mode = false) const;

protected:
    static void _bind_methods();
};

}  // namespace evolution::godot_extension
