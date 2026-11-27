#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "evolution/sim/components/core.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_morphology.h"
#include "evolution/sim/math_types.h"

namespace evolution::sim_api {

struct SnapshotConfig {
    std::uint32_t max_plants{50'000};
    std::uint32_t max_creatures{50'000};
    bool include_terrain{true};
    bool include_water{true};
    bool include_biomes{true};
    /// Soil columns are live but slow; the runner refreshes them every few ticks.
    bool include_soil{false};
    /// Scent fields, wind and carcasses for the overlay; refreshed with the soil.
    bool include_scent{false};
    /// EVOL_FLORA_V2/V3 landscape fields for terrain splatting (empty when both are off).
    bool include_landscape{true};
};

struct TerrainSnapshot {
    int width{0};
    int height{0};
    double cell_size{1.0};
    double min_y{0.0};
    double max_y{0.0};
    std::vector<float> heights{};
};

struct WaterSnapshot {
    int width{0};
    int height{0};
    double cell_size{1.0};
    double water_level{0.0};
    double shore_band_max{0.0};
    std::vector<float> depths{};
};

/// Live soil columns (the runtime SoilVolume is one layer tall), row-major x then z.
/// Read-only view for the viewer's island cross-section.
struct SoilSnapshot {
    int width{0};
    int depth{0};
    double voxel_size{1.0};
    float max_nitrogen{0.0F};
    float max_water{0.0F};
    std::vector<float> nitrogen{};
    std::vector<float> water{};
};

/// Scent overlay (EVOL_SCENT), read-only. Each value is the receptor response in [0, 1] at the
/// fixed olfactory acuity, so 0 is below the detection floor: trails (mean density over
/// `cell_size` cells, row-major x then z), airborne odour per air cell, and the regional wind.
/// Empty when scent is off.
struct ScentSnapshot {
    int width{0};
    int depth{0};
    double cell_size{0.0};
    std::vector<float> plant_trail{};
    std::vector<float> meat_trail{};
    int air_width{0};
    int air_depth{0};
    double air_cell_size{0.0};
    std::vector<float> air_plant{};
    std::vector<float> air_meat{};
    float wind_x{0.0F};
    float wind_z{0.0F};
};

/// EVOL_FLORA_V2 landscape fields, one value per flora cell, row-major x then z. Empty when
/// flora V2 is off. Refreshed by each coarse flora update; a static state republishes the same bits.
struct LandscapeFieldSnapshot {
    int width{0};
    int depth{0};
    double cell_size{1.0};
    std::vector<float> humus{};             ///< Mineral-associated humus lots.
    std::vector<float> soil_moisture{};     ///< Topsoil water / topsoil capacity, [0, 1].
    std::vector<float> compaction_trail{};  ///< Trail compaction s at the last update, [0, 1].
    std::vector<float> canopy_shade{};      ///< 1 - transmitted fraction of the unit-illumination pass.
    std::vector<float> soil_linear_rgb{};   ///< Humus-darkened linear soil reflectance, 3 per cell.
};

struct CarcassVisual {
    sim::Vec3 position{};
    float energy{0.0F};
};

struct BiomeSnapshot {
    int width{0};
    int height{0};
    double cell_size{1.0};
    std::vector<std::uint8_t> biome_ids{};
};

/// One trunk segment of the developed body plan, front to rear, world metres.
struct BodySegmentVisual {
    float length{0.0F};
    float girth{0.0F};
    float leg_length{0.0F};
    float leg_thickness{0.0F};
    std::uint8_t legs{0};
};

struct CreatureVisualTraits {
    /// RawOpticsV1 linear reflectance averaged over both coat stripes.
    std::array<float, 3> linear_coat_rgb{};
    float stripe_contrast{0.0F};
    /// Legacy genome primitive (0 sphere, 1 capsule, 2 box); the body plan below supersedes it.
    std::uint8_t body_family{0};
    float size{1.0F};
    std::uint8_t limb_count_hint{4};
    std::uint32_t pattern_seed{0};
    std::uint8_t diet_visual_class{0};
    std::uint8_t species_visual_class{0};
    /// Developed body-plan envelope in metres: length along heading including
    /// head, neck and tail; height from the foot plane. Growth is carried by `size`.
    float body_length{1.0F};
    float body_height{1.0F};
    float body_width{1.0F};
    float shell_thickness_m{0.0F};
    float limb_radius_m{0.0F};
    float mouth_diameter_m{0.0F};
    float eye_diameter_m{0.0F};
    float reserve_volume_m3{0.0F};
    float brood_volume_m3{0.0F};
    /// Heritable genome tint in [0, 1] per channel; drifts under mutation.
    float genome_color_r{0.5F};
    float genome_color_g{0.5F};
    float genome_color_b{0.5F};
    /// Normalised body mass density in [0, 1] (light to dense).
    float density{0.5F};
    /// Normalised brain complexity in [0, 1] from genome brain parameters.
    float brain_complexity{0.0F};
    /// Genome generation metadata; runtime lineage depth may differ for asexual offspring.
    std::uint32_t generation{0};
    /// Evolvable body plan (documentation/simulation/body_plan.md); immutable per genome_id.
    std::uint8_t segment_count{1};
    std::uint8_t leg_pairs{0};
    float hip_height{0.0F};
    float neck_length{0.0F};
    float tail_length{0.0F};
    float armour{0.0F};
    float mouth{0.5F};
    std::array<BodySegmentVisual, 8> segments{};
};

/// Locked render contract shared with the GDExtension: 24 binary32 = six RGBA32F texels.
using sim::PlantMorphology;
using sim::TraitTexels;
using sim::trait_texels;
static_assert(sizeof(PlantMorphology) == 96);
static_assert(sizeof(TraitTexels) == 6 * 4 * sizeof(float));
/// FloraV3 render contract: 44 binary32 = eleven RGBA32F texels.
using sim::PlantMorphologyV3;
static_assert(sizeof(PlantMorphologyV3) == 176);

/// Fixed growth-form archetype. Superseded by PlantRenderInstance::morphology, which a legacy
/// plant fills with a projection of its archetype dimensions.
struct PlantVisualTraits {
    std::uint8_t archetype{0};
    float scale{1.0F};
    std::uint8_t biome{0};
    std::uint8_t water_zone{0};
};

struct CreatureRenderInstance {
    sim::EntityStableId id{0};
    sim::Vec3 position{};
    sim::Vec3 velocity{};
    sim::Vec3 heading{1.0, 0.0, 0.0};
    double energy_fraction{0.0};
    double health_fraction{1.0};
    std::uint64_t genome_id{0};
    std::uint32_t species_id{0};
    sim::DietType diet{sim::DietType::Herbivore};
    CreatureVisualTraits visual_traits{};
    float ground_clearance{0.0F}; ///< Physics origin to lower support point, in metres.
    float infection_load{0.0F};
    float immune_investment{0.0F};
};

struct PlantRenderInstance {
    sim::EntityStableId id{0};
    sim::Vec3 position{};
    float radius{0.0F};
    float energy_fraction{0.0F};
    std::uint8_t species_id{0};
    sim::WaterZone zone{sim::WaterZone::Terrestrial};
    PlantVisualTraits visual_traits{};
    float height{0.25F};
    float crown_radius{0.75F};
    float foliage_fraction{1.0F};
    float development{1.0F};
    float stress{0.0F};
    /// Expressed shape. Flora V2 plants carry their funded tissue; legacy plants a projection of
    /// height, crown and foliage (no stems, lean or sockets).
    PlantMorphology morphology{};
};

/// Flora V2 render ids never collide with ECS stable ids.
inline constexpr sim::EntityStableId kFloraV2IdBit = sim::EntityStableId{1} << 62U;
/// Flora V3 render ids never collide with ECS or V2 ids.
inline constexpr sim::EntityStableId kFloraV3IdBit = sim::EntityStableId{1} << 61U;

/// One live FloraV3 plant: stable id, anchor on the terrain, and its committed morphology.
struct FloraV3PlantRow {
    sim::EntityStableId id{0};
    sim::Vec3 position{};
    PlantMorphologyV3 morphology{};
};

/// Immutable receiver optics from one FloraV3 diagnostic illumination commit.
struct CanopyOpticalSnapshot {
    int width{0};
    int depth{0};
    double cell_m{1.0};
    std::uint64_t commit_tick{0};  ///< Completed-tick convention, as in WorldSnapshot.
    // Cell-major, seven bands per cell, from ground to crown.
    std::vector<float> band_lai;
    std::vector<float> band_lma_moment;  ///< Sum of LAI times (LMA - 40) / 200.
    std::vector<float> herb_area;        ///< Receiver LAI contributed by plants with zero stems.
};

struct OverlayMetric {
    sim::Vec3 position{};
    float value{0.0F};
    std::uint32_t kind{0};
};

struct TelemetryHudSnapshot {
    std::uint32_t plant_count{0};
    std::uint32_t creature_count{0};
    double total_plant_energy{0.0};
    double total_creature_energy{0.0};
    double p50_frame_ms{0.0};
    double latest_frame_ms{0.0};
    /// Solar day position in [0, 1); 0 is solar noon. Derived from sim time.
    double solar_phase{0.0};
    /// Light fraction plants receive this tick (sim::solar_daylight).
    double daylight{1.0};
};

struct WorldSnapshot {
    double sim_time{0.0};
    std::uint64_t tick_count{0};
    TerrainSnapshot terrain{};
    WaterSnapshot water{};
    BiomeSnapshot biomes{};
    SoilSnapshot soil{};
    ScentSnapshot scent{};
    std::vector<CarcassVisual> carcasses{};  ///< filled with include_scent (EVOL_CARCASSES)
    std::vector<PlantRenderInstance> plants{};
    /// EVOL_FLORA_V2 plants (own stable-id space, kFloraV2IdBit set); empty when it is off.
    std::vector<PlantRenderInstance> flora_v2_plants{};
    /// EVOL_FLORA_V3 plants (kFloraV3IdBit set); empty when it is off.
    std::vector<FloraV3PlantRow> flora_v3_plants{};
    LandscapeFieldSnapshot landscape{};
    std::shared_ptr<const CanopyOpticalSnapshot> canopy_optics{};
    std::vector<CreatureRenderInstance> creatures{};
    std::vector<OverlayMetric> overlays{};
    TelemetryHudSnapshot hud{};
};

}  // namespace evolution::sim_api
