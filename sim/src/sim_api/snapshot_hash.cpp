#include "evolution/sim_api/snapshot_hash.h"

#include <array>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace evolution::sim_api {
namespace {

constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void mix(std::uint64_t& hash, std::uint64_t value) noexcept {
    for (int i = 0; i < 8; ++i) {
        hash ^= (value >> (i * 8)) & 0xFFU;
        hash *= kFnvPrime;
    }
}

void mix_bool(std::uint64_t& hash, bool value) noexcept {
    mix(hash, value ? 1U : 0U);
}

void mix_float(std::uint64_t& hash, double value, double scale = 1'000'000.0) noexcept {
    if (!std::isfinite(value)) {
        mix(hash, std::numeric_limits<std::uint64_t>::max());
        return;
    }
    const auto quantized = static_cast<std::int64_t>(std::llround(value * scale));
    mix(hash, static_cast<std::uint64_t>(quantized));
}

void mix_vec3(std::uint64_t& hash, const sim::Vec3& value) noexcept {
    mix_float(hash, value.x);
    mix_float(hash, value.y);
    mix_float(hash, value.z);
}

void mix_range(std::uint64_t& hash, const DirtyRange& range) noexcept {
    mix(hash, range.begin);
    mix(hash, range.end);
}

void mix_creature(std::uint64_t& hash, const CreatureRenderInstance& creature) noexcept {
    mix(hash, creature.id);
    mix_vec3(hash, creature.position);
    mix_vec3(hash, creature.velocity);
    mix_vec3(hash, creature.heading);
    mix_float(hash, creature.energy_fraction);
    mix_float(hash, creature.health_fraction);
    mix_float(hash, creature.infection_load);
    mix_float(hash, creature.immune_investment);
    mix(hash, creature.genome_id);
    mix(hash, creature.species_id);
    mix(hash, static_cast<std::uint64_t>(creature.diet));
    mix_float(hash, creature.ground_clearance);
    mix(hash, creature.visual_traits.body_family);
    mix_float(hash, creature.visual_traits.size);
    mix(hash, creature.visual_traits.limb_count_hint);
    mix(hash, creature.visual_traits.pattern_seed);
    mix(hash, creature.visual_traits.diet_visual_class);
    mix(hash, creature.visual_traits.species_visual_class);
    mix_float(hash, creature.visual_traits.body_length);
    mix_float(hash, creature.visual_traits.body_height);
    mix_float(hash, creature.visual_traits.body_width);
    mix_float(hash, creature.visual_traits.genome_color_r);
    mix_float(hash, creature.visual_traits.genome_color_g);
    mix_float(hash, creature.visual_traits.genome_color_b);
    mix_float(hash, creature.visual_traits.density);
    mix_float(hash, creature.visual_traits.brain_complexity);
    mix(hash, creature.visual_traits.generation);
    mix(hash, creature.visual_traits.segment_count);
    mix(hash, creature.visual_traits.leg_pairs);
    mix_float(hash, creature.visual_traits.hip_height);
    mix_float(hash, creature.visual_traits.neck_length);
    mix_float(hash, creature.visual_traits.tail_length);
    mix_float(hash, creature.visual_traits.armour);
    mix_float(hash, creature.visual_traits.mouth);
    const auto& traits = creature.visual_traits;
    if (traits.shell_thickness_m != 0.0F || traits.limb_radius_m != 0.0F ||
        traits.mouth_diameter_m != 0.0F || traits.eye_diameter_m != 0.0F ||
        traits.reserve_volume_m3 != 0.0F || traits.brood_volume_m3 != 0.0F) {
        mix_float(hash, traits.shell_thickness_m);
        mix_float(hash, traits.limb_radius_m);
        mix_float(hash, traits.mouth_diameter_m);
        mix_float(hash, traits.eye_diameter_m);
        mix_float(hash, traits.reserve_volume_m3);
        mix_float(hash, traits.brood_volume_m3);
    }
    for (const auto& segment : creature.visual_traits.segments) {
        mix_float(hash, segment.length);
        mix_float(hash, segment.girth);
        mix_float(hash, segment.leg_length);
        mix_float(hash, segment.leg_thickness);
        mix(hash, segment.legs);
    }
}

void mix_plant(std::uint64_t& hash, const PlantRenderInstance& plant) noexcept {
    mix(hash, plant.id);
    mix_vec3(hash, plant.position);
    mix_float(hash, plant.radius);
    mix_float(hash, plant.energy_fraction);
    mix(hash, plant.species_id);
    mix(hash, static_cast<std::uint64_t>(plant.zone));
    mix(hash, plant.visual_traits.archetype);
    mix_float(hash, plant.visual_traits.scale);
    mix(hash, plant.visual_traits.biome);
    mix(hash, plant.visual_traits.water_zone);
    mix_float(hash, plant.height);
    mix_float(hash, plant.crown_radius);
    mix_float(hash, plant.foliage_fraction);
    mix_float(hash, plant.development);
    mix_float(hash, plant.stress);
    for (const auto& texel : trait_texels(plant.morphology)) {
        for (const float value : texel) mix(hash, std::bit_cast<std::uint32_t>(value));
    }
}

void mix_field(std::uint64_t& hash, const std::vector<float>& values) noexcept {
    mix(hash, values.size());
    for (const float value : values) mix(hash, std::bit_cast<std::uint32_t>(value));
}

template <typename T>
void mix_stable_ids(std::uint64_t& hash, const std::vector<T>& ids) noexcept {
    mix(hash, ids.size());
    for (const auto id : ids) {
        mix(hash, static_cast<std::uint64_t>(id));
    }
}

}  // namespace

std::uint64_t hash_render_snapshot(const RenderSnapshot& snapshot,
                                   SnapshotHashOptions options) noexcept {
    std::uint64_t hash = kFnvOffset;

    mix(hash, snapshot.header.tick);
    mix_float(hash, snapshot.header.sim_time_s);
    mix_float(hash, snapshot.header.fixed_dt_s);

    mix(hash, snapshot.world.tick_count);
    mix_float(hash, snapshot.world.sim_time);

    mix(hash, snapshot.world.plants.size());
    for (const auto& plant : snapshot.world.plants) {
        mix_plant(hash, plant);
    }

    // Flora V2 rows and fields; both empty (and absent from the hash) when flora V2 is off.
    if (!snapshot.world.flora_v2_plants.empty() || snapshot.world.landscape.width != 0) {
        mix(hash, snapshot.world.flora_v2_plants.size());
        for (const auto& plant : snapshot.world.flora_v2_plants) {
            mix_plant(hash, plant);
        }
        const auto& field = snapshot.world.landscape;
        mix(hash, static_cast<std::uint64_t>(field.width));
        mix(hash, static_cast<std::uint64_t>(field.depth));
        mix_field(hash, field.humus);
        mix_field(hash, field.soil_moisture);
        mix_field(hash, field.compaction_trail);
        mix_field(hash, field.canopy_shade);
        mix_field(hash, field.soil_linear_rgb);
    }

    // Flora V3 rows: absent from the hash when flora V3 is off.
    if (!snapshot.world.flora_v3_plants.empty()) {
        mix(hash, snapshot.world.flora_v3_plants.size());
        for (const auto& plant : snapshot.world.flora_v3_plants) {
            mix(hash, plant.id);
            mix_vec3(hash, plant.position);
            const auto texels = std::bit_cast<std::array<std::uint32_t, 44>>(plant.morphology);
            for (const std::uint32_t value : texels) mix(hash, value);
        }
    }

    mix(hash, snapshot.world.creatures.size());
    for (const auto& creature : snapshot.world.creatures) {
        mix_creature(hash, creature);
    }

    mix(hash, snapshot.world.overlays.size());
    for (const auto& overlay : snapshot.world.overlays) {
        mix_vec3(hash, overlay.position);
        mix_float(hash, overlay.value);
        mix(hash, overlay.kind);
    }

    mix(hash, snapshot.world.hud.plant_count);
    mix(hash, snapshot.world.hud.creature_count);
    mix_float(hash, snapshot.world.hud.total_plant_energy);
    mix_float(hash, snapshot.world.hud.total_creature_energy);

    if (options.include_diff) {
        mix_bool(hash, snapshot.diff.full_refresh);
        mix(hash, snapshot.diff.dirty_creature_ranges.size());
        for (const auto& range : snapshot.diff.dirty_creature_ranges) {
            mix_range(hash, range);
        }
        mix(hash, snapshot.diff.dirty_plant_ranges.size());
        for (const auto& range : snapshot.diff.dirty_plant_ranges) {
            mix_range(hash, range);
        }
        mix_stable_ids(hash, snapshot.diff.spawned_creatures);
        mix_stable_ids(hash, snapshot.diff.removed_creatures);
        mix_stable_ids(hash, snapshot.diff.spawned_plants);
        mix_stable_ids(hash, snapshot.diff.removed_plants);
    }

    return hash;
}

}  // namespace evolution::sim_api
