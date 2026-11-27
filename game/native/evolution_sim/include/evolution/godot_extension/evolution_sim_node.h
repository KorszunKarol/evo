#pragma once

#include <cstdint>
#include <memory>
#include <optional>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include "evolution/godot_extension/flora_diorama_packer.h"
#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim_api/product_runtime.h"

namespace evolution::sim {
class JobSystem;
}

namespace evolution::godot_extension {

class EvolutionSimNode : public godot::Node {
    GDCLASS(EvolutionSimNode, godot::Node)

public:
    EvolutionSimNode();
    ~EvolutionSimNode() override;

    void reset_sim(int worker_count = 0, bool serial_jobs = false);
    void set_scenario_name(const godot::String& scenario_name);
    /// NAME=VALUE switches (EVOL_SCENT=1, ...), applied when the scenario is next built.
    void set_scenario_overrides(const godot::PackedStringArray& overrides);
    void set_telemetry_profile(const godot::String& profile);
    void tick_once();
    void set_paused(bool paused) noexcept;
    [[nodiscard]] bool is_paused() const noexcept { return paused_; }
    [[nodiscard]] godot::Dictionary start_product_runtime();
    void stop_product_runtime();
    [[nodiscard]] bool poll_render_snapshot();
    [[nodiscard]] godot::Dictionary get_plant_render_state(int max_instances = 50000);
    /// EVOL_FLORA_V2 rows for Architecture A: stable ids, world positions, the 24-float
    /// PlantMorphology per row (six RGBA32F texels) and the landscape splat fields.
    [[nodiscard]] godot::Dictionary get_flora_trait_state(int max_instances = 50000) const;
    /// EVOL_FLORA_V3 rows: stable ids, anchor positions, the 44-float PlantMorphologyV3 per row
    /// (eleven RGBA32F texels) and the landscape splat fields.
    [[nodiscard]] godot::Dictionary get_flora_v3_trait_state(int max_instances = 50000) const;
    [[nodiscard]] godot::Dictionary get_canopy_gi_state(double sun_elevation_sin);
    /// Prepares both RGBAF pages for this sim's diorama renderer and retains the current rows.
    [[nodiscard]] godot::Dictionary prepare_flora_trait_pages(const godot::PackedInt64Array& ids,
                                                              const godot::PackedFloat32Array& positions,
                                                              const godot::PackedFloat32Array& texels,
                                                              int texel_width, bool restart);
    /// Native FloraDioramaRenderer classify() + _place_instances(): "choices" (per row), and per
    /// ascending (form, tile x, tile z) key in "keys" its MultiMesh "buffers" and "aabbs".
    [[nodiscard]] godot::Dictionary pack_flora_diorama_tiles(const godot::PackedFloat32Array& positions,
                                                             const godot::PackedFloat32Array& rows, int texel_width,
                                                             double cell_metres, double tile_metres,
                                                             int row_slots,
                                                             const godot::PackedInt32Array& previous_choices = {}) const;
    /// Per-creature motion state keyed by stable ID, for frame-rate interpolation
    /// and procedural animation in the viewer. Returns its append-only row stride.
    [[nodiscard]] godot::Dictionary get_creature_motion_state(int max_instances = 50000) const;
    [[nodiscard]] godot::Dictionary get_visual_truth_snapshot() const;
    [[nodiscard]] godot::Dictionary probe_visual_truth_field(std::int64_t id, bool plant,
                                                            const godot::String& field, double value) const;
    [[nodiscard]] godot::Dictionary get_current_snapshot_diff() const;
    [[nodiscard]] godot::Dictionary get_current_render_hud() const;
    [[nodiscard]] godot::Dictionary get_soil_section() const;
    [[nodiscard]] godot::Dictionary get_scent_overlay() const;
    [[nodiscard]] godot::Dictionary get_static_terrain();
    [[nodiscard]] godot::Dictionary get_static_water();
    [[nodiscard]] godot::Dictionary get_static_biomes();
    [[nodiscard]] godot::Dictionary get_runtime_stats() const;

    [[nodiscard]] double get_sim_time() const noexcept;
    [[nodiscard]] std::int64_t get_tick_count() const noexcept;

    [[nodiscard]] godot::Dictionary get_hud();
    [[nodiscard]] godot::Dictionary inspect_entity(std::int64_t stable_id) const;
    [[nodiscard]] godot::Dictionary inspect_brain(std::int64_t stable_id) const;
    [[nodiscard]] godot::PackedInt64Array query_entities(godot::Vector3 center,
                                                         double radius,
                                                         bool include_plants = true,
                                                         bool include_creatures = true) const;
    [[nodiscard]] std::int64_t pick_nearest(godot::Vector3 origin,
                                            godot::Vector3 direction,
                                            double max_distance = 1000.0) const;

    [[nodiscard]] godot::Dictionary spawn_plant(godot::Vector3 position,
                                                int species_id = 0,
                                                double energy = 0.0);
    [[nodiscard]] godot::Dictionary kill_entity(std::int64_t stable_id);
    [[nodiscard]] godot::Dictionary add_energy(std::int64_t stable_id, double amount);
    [[nodiscard]] godot::Dictionary remove_energy(std::int64_t stable_id, double amount);
    [[nodiscard]] godot::Dictionary select_entity(std::int64_t stable_id);
    [[nodiscard]] godot::Dictionary tag_entity(std::int64_t stable_id, godot::String tag);

protected:
    static void _bind_methods();

private:
    static godot::Dictionary pack_plants(const sim_api::WorldSnapshot& world, std::uint64_t sequence,
                                         int limit, godot::PackedFloat32Array& buffer,
                                         godot::PackedInt64Array& ids);
    static godot::Dictionary pack_creatures(const sim_api::WorldSnapshot& world, std::uint64_t sequence, int limit);
    static godot::Dictionary truth_reference(const sim_api::WorldSnapshot& world);
    [[nodiscard]] sim_api::EvolutionSim& sim();
    [[nodiscard]] const sim_api::EvolutionSim& sim() const;
    [[nodiscard]] godot::Dictionary submit_command(const sim_api::SimCommand& command);

    std::unique_ptr<sim_api::EvolutionSim> sim_{};
    std::unique_ptr<sim_api::ProductRuntime> runtime_{};
    sim_api::RenderFrameView current_frame_{};
    godot::PackedFloat32Array plant_multimesh_buffer_{};
    godot::PackedInt64Array plant_ids_{};
    struct FloraTraitCommit {
        godot::PackedInt64Array ids;
        godot::PackedFloat32Array positions;
        godot::PackedFloat32Array texels;
        int texel_width = 0;
        std::size_t capacity = 0;
    } flora_trait_commit_;
    struct CanopyGiCommit {
        std::uint64_t tick = 0;
        int sun_bin = 0;
        godot::Dictionary textures;
    };
    std::optional<CanopyGiCommit> canopy_gi_commit_{};
    std::unique_ptr<sim::JobSystem> canopy_gi_jobs_{};
    mutable FloraDioramaPack diorama_pack_{};
    sim_api::SimConfig config_{};
    bool paused_{false};
};

}  // namespace evolution::godot_extension
