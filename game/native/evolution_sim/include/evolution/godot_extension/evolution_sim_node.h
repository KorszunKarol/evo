#pragma once

#include <cstdint>
#include <memory>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/vector3.hpp>

#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim_api/product_runtime.h"

namespace evolution::godot_extension {

class EvolutionSimNode : public godot::Node {
    GDCLASS(EvolutionSimNode, godot::Node)

public:
    EvolutionSimNode();
    ~EvolutionSimNode() override;

    void reset_sim(int preset = 0, int worker_count = 0, bool serial_jobs = false);
    void set_scenario_name(const godot::String& scenario_name);
    void set_telemetry_profile(const godot::String& profile);
    void tick_once();
    void set_paused(bool paused) noexcept;
    [[nodiscard]] bool is_paused() const noexcept { return paused_; }
    void set_time_scale(double scale);
    [[nodiscard]] double get_time_scale() const noexcept { return time_scale_; }
    [[nodiscard]] godot::Dictionary start_product_runtime();
    void stop_product_runtime();
    [[nodiscard]] bool poll_render_snapshot();
    [[nodiscard]] godot::PackedFloat32Array build_plant_multimesh_buffer(int max_instances = 50000);
    [[nodiscard]] godot::PackedFloat32Array build_creature_multimesh_buffer(int max_instances = 50000);
    /// Per-creature motion state keyed by stable ID, for frame-rate interpolation
    /// and procedural animation in the viewer. See kCreatureMotionStride.
    [[nodiscard]] godot::Dictionary get_creature_motion_state(int max_instances = 50000) const;
    [[nodiscard]] godot::Dictionary get_current_snapshot_diff() const;
    [[nodiscard]] godot::Dictionary get_current_render_hud() const;
    [[nodiscard]] godot::Dictionary get_static_terrain();
    [[nodiscard]] godot::Dictionary get_static_water();
    [[nodiscard]] godot::Dictionary get_static_biomes();
    [[nodiscard]] godot::Dictionary get_runtime_stats() const;

    [[nodiscard]] double get_sim_time() const noexcept;
    [[nodiscard]] std::int64_t get_tick_count() const noexcept;

    [[nodiscard]] godot::Dictionary get_hud();
    [[nodiscard]] godot::Dictionary inspect_entity(std::int64_t stable_id) const;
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
    [[nodiscard]] sim_api::EvolutionSim& sim();
    [[nodiscard]] const sim_api::EvolutionSim& sim() const;
    [[nodiscard]] godot::Dictionary submit_command(const sim_api::SimCommand& command);

    std::unique_ptr<sim_api::EvolutionSim> sim_{};
    std::unique_ptr<sim_api::ProductRuntime> runtime_{};
    sim_api::RenderFrameView current_frame_{};
    godot::PackedFloat32Array plant_multimesh_buffer_{};
    godot::PackedFloat32Array creature_multimesh_buffer_{};
    std::uint64_t packed_plant_snapshot_seq_{0};
    std::uint64_t packed_creature_snapshot_seq_{0};
    int packed_plant_limit_{0};
    int packed_creature_limit_{0};
    sim_api::SimConfig config_{};
    bool paused_{false};
    double time_scale_{1.0};
};

}  // namespace evolution::godot_extension
