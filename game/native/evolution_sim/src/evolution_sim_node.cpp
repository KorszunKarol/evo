#include "evolution/godot_extension/evolution_sim_node.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>

namespace evolution::godot_extension {

namespace {

[[nodiscard]] sim::Vec3 to_sim(const godot::Vector3& v) noexcept {
    return sim::Vec3{static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)};
}

[[nodiscard]] godot::Vector3 to_godot(const sim::Vec3& v) noexcept {
    return godot::Vector3(static_cast<real_t>(v.x),
                          static_cast<real_t>(v.y),
                          static_cast<real_t>(v.z));
}

[[nodiscard]] sim_api::ScenarioPreset preset_from_int(int preset) noexcept {
    switch (preset) {
        case 1: return sim_api::ScenarioPreset::Benchmark;
        case 2: return sim_api::ScenarioPreset::Profile;
        case 3: return sim_api::ScenarioPreset::MemoryAblation;
        case 4: return sim_api::ScenarioPreset::MemoryShowcase;
        default: return sim_api::ScenarioPreset::Default;
    }
}

[[nodiscard]] const char* scenario_name_from_int(int preset) noexcept {
    switch (preset) {
        case 1: return "benchmark";
        case 2: return "profile";
        case 3: return "memory_ablation";
        case 4: return "memory_showcase";
        default: return "default";
    }
}

[[nodiscard]] sim::TelemetryProfile telemetry_profile_from_string(const godot::String& profile) noexcept {
    const std::string text = profile.to_lower().utf8().get_data();
    if (text == "summary") {
        return sim::TelemetryProfile::Summary;
    }
    if (text == "lean") {
        return sim::TelemetryProfile::Lean;
    }
    if (text == "sampled") {
        return sim::TelemetryProfile::Sampled;
    }
    if (text == "standard") {
        return sim::TelemetryProfile::Standard;
    }
    if (text == "forensic") {
        return sim::TelemetryProfile::Forensic;
    }
    return sim::TelemetryProfile::Off;
}

[[nodiscard]] godot::Dictionary result_to_dict(const sim_api::CommandResult& result) {
    godot::Dictionary out;
    out["ok"] = result.ok();
    out["code"] = static_cast<int>(result.code);
    out["message"] = godot::String(result.message.c_str());
    return out;
}

}  // namespace

EvolutionSimNode::EvolutionSimNode() {
}

EvolutionSimNode::~EvolutionSimNode() = default;

void EvolutionSimNode::_bind_methods() {
    using godot::D_METHOD;

    godot::ClassDB::bind_method(D_METHOD("reset_sim", "preset", "worker_count", "serial_jobs"),
                                &EvolutionSimNode::reset_sim,
                                DEFVAL(0),
                                DEFVAL(0),
                                DEFVAL(false));
    godot::ClassDB::bind_method(D_METHOD("set_scenario_name", "scenario_name"),
                                &EvolutionSimNode::set_scenario_name);
    godot::ClassDB::bind_method(D_METHOD("set_telemetry_profile", "profile"),
                                &EvolutionSimNode::set_telemetry_profile);
    godot::ClassDB::bind_method(D_METHOD("tick_once"), &EvolutionSimNode::tick_once);
    godot::ClassDB::bind_method(D_METHOD("start_product_runtime"), &EvolutionSimNode::start_product_runtime);
    godot::ClassDB::bind_method(D_METHOD("stop_product_runtime"), &EvolutionSimNode::stop_product_runtime);
    godot::ClassDB::bind_method(D_METHOD("poll_render_snapshot"), &EvolutionSimNode::poll_render_snapshot);
    godot::ClassDB::bind_method(D_METHOD("build_plant_multimesh_buffer", "max_instances"),
                                &EvolutionSimNode::build_plant_multimesh_buffer,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("build_creature_multimesh_buffer", "max_instances"),
                                &EvolutionSimNode::build_creature_multimesh_buffer,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_creature_motion_state", "max_instances"),
                                &EvolutionSimNode::get_creature_motion_state,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_current_snapshot_diff"),
                                &EvolutionSimNode::get_current_snapshot_diff);
    godot::ClassDB::bind_method(D_METHOD("get_current_render_hud"),
                                &EvolutionSimNode::get_current_render_hud);
    godot::ClassDB::bind_method(D_METHOD("get_static_terrain"), &EvolutionSimNode::get_static_terrain);
    godot::ClassDB::bind_method(D_METHOD("get_static_water"), &EvolutionSimNode::get_static_water);
    godot::ClassDB::bind_method(D_METHOD("get_static_biomes"), &EvolutionSimNode::get_static_biomes);
    godot::ClassDB::bind_method(D_METHOD("get_runtime_stats"), &EvolutionSimNode::get_runtime_stats);
    godot::ClassDB::bind_method(D_METHOD("set_paused", "paused"), &EvolutionSimNode::set_paused);
    godot::ClassDB::bind_method(D_METHOD("is_paused"), &EvolutionSimNode::is_paused);
    godot::ClassDB::bind_method(D_METHOD("set_time_scale", "scale"), &EvolutionSimNode::set_time_scale);
    godot::ClassDB::bind_method(D_METHOD("get_time_scale"), &EvolutionSimNode::get_time_scale);
    godot::ClassDB::bind_method(D_METHOD("get_sim_time"), &EvolutionSimNode::get_sim_time);
    godot::ClassDB::bind_method(D_METHOD("get_tick_count"), &EvolutionSimNode::get_tick_count);

    godot::ClassDB::bind_method(D_METHOD("get_hud"), &EvolutionSimNode::get_hud);
    godot::ClassDB::bind_method(D_METHOD("inspect_entity", "stable_id"),
                                &EvolutionSimNode::inspect_entity);
    godot::ClassDB::bind_method(D_METHOD("query_entities",
                                         "center",
                                         "radius",
                                         "include_plants",
                                         "include_creatures"),
                                &EvolutionSimNode::query_entities,
                                DEFVAL(true),
                                DEFVAL(true));
    godot::ClassDB::bind_method(D_METHOD("pick_nearest", "origin", "direction", "max_distance"),
                                &EvolutionSimNode::pick_nearest,
                                DEFVAL(1000.0));

    godot::ClassDB::bind_method(D_METHOD("spawn_plant", "position", "species_id", "energy"),
                                &EvolutionSimNode::spawn_plant,
                                DEFVAL(0),
                                DEFVAL(0.0));
    godot::ClassDB::bind_method(D_METHOD("kill_entity", "stable_id"), &EvolutionSimNode::kill_entity);
    godot::ClassDB::bind_method(D_METHOD("add_energy", "stable_id", "amount"),
                                &EvolutionSimNode::add_energy);
    godot::ClassDB::bind_method(D_METHOD("remove_energy", "stable_id", "amount"),
                                &EvolutionSimNode::remove_energy);
    godot::ClassDB::bind_method(D_METHOD("select_entity", "stable_id"),
                                &EvolutionSimNode::select_entity);
    godot::ClassDB::bind_method(D_METHOD("tag_entity", "stable_id", "tag"),
                                &EvolutionSimNode::tag_entity);
}

sim_api::EvolutionSim& EvolutionSimNode::sim() {
    if (!sim_) {
        sim_ = std::make_unique<sim_api::EvolutionSim>(config_);
    }
    return *sim_;
}

const sim_api::EvolutionSim& EvolutionSimNode::sim() const {
    if (!sim_) {
        throw std::runtime_error("EvolutionSimNode has not been initialized");
    }
    return *sim_;
}

void EvolutionSimNode::reset_sim(int preset, int worker_count, bool serial_jobs) {
    stop_product_runtime();
    config_.preset = preset_from_int(preset);
    config_.scenario_name = scenario_name_from_int(preset);
    config_.worker_count = static_cast<std::uint32_t>(std::max(0, worker_count));
    config_.serial_jobs = serial_jobs;
    sim_ = std::make_unique<sim_api::EvolutionSim>(config_);
}

void EvolutionSimNode::set_scenario_name(const godot::String& scenario_name) {
    stop_product_runtime();
    config_.scenario_name = scenario_name.utf8().get_data();
    if (sim_) {
        sim_ = std::make_unique<sim_api::EvolutionSim>(config_);
    }
}

void EvolutionSimNode::set_telemetry_profile(const godot::String& profile) {
    const sim::TelemetryProfile parsed = telemetry_profile_from_string(profile);
    config_.telemetry_profile = parsed;
    config_.telemetry_enabled = parsed != sim::TelemetryProfile::Off;
    if (runtime_) {
        stop_product_runtime();
    }
    if (sim_) {
        sim_ = std::make_unique<sim_api::EvolutionSim>(config_);
    }
}

void EvolutionSimNode::set_paused(bool paused) noexcept {
    paused_ = paused;
    if (runtime_) {
        runtime_->set_paused(paused);
    }
}

godot::Dictionary EvolutionSimNode::start_product_runtime() {
    if (runtime_) {
        runtime_->stop();
        runtime_.reset();
    }
    sim_.reset();
    current_frame_ = {};

    sim_api::ProductTimePolicy policy{};
    policy.mode = paused_ ? sim_api::RuntimeMode::ProductPaused : sim_api::RuntimeMode::ProductRealtime;
    // Product presentation is intentionally slower than wall-clock so organisms
    // remain readable while the fixed simulation timestep stays deterministic.
    policy.target_sim_ticks_per_second = 20.0;
    policy.max_catchup_ticks_per_loop = 2;
    policy.snapshot_every_n_ticks = 1;
    policy.publish_snapshots = true;
    policy.sleep_to_realtime = true;

    runtime_ = std::make_unique<sim_api::ProductRuntime>();
    return result_to_dict(runtime_->start(config_, policy));
}

void EvolutionSimNode::stop_product_runtime() {
    if (runtime_) {
        runtime_->stop();
        runtime_.reset();
    }
    current_frame_ = {};
}

bool EvolutionSimNode::poll_render_snapshot() {
    if (!runtime_) {
        current_frame_ = {};
        return false;
    }
    const double presentation_time = runtime_->stats().sim_time_s;
    return runtime_->acquire_render_frame(current_frame_, presentation_time);
}

godot::PackedFloat32Array EvolutionSimNode::build_plant_multimesh_buffer(int max_instances) {
    if (!current_frame_.current) {
        plant_multimesh_buffer_.resize(0);
        return plant_multimesh_buffer_;
    }
    const auto& snapshot = *current_frame_.current;
    const int count = std::min<int>(std::max(0, max_instances),
                                    static_cast<int>(snapshot.world.plants.size()));
    if (packed_plant_snapshot_seq_ == snapshot.header.snapshot_seq &&
        packed_plant_limit_ == max_instances &&
        plant_multimesh_buffer_.size() == count * 16) {
        return plant_multimesh_buffer_;
    }

    const bool can_patch =
        !snapshot.diff.full_refresh &&
        packed_plant_snapshot_seq_ != 0 &&
        packed_plant_limit_ == max_instances &&
        plant_multimesh_buffer_.size() == count * 16;
    if (!can_patch) {
        plant_multimesh_buffer_.resize(count * 16);
    }
    auto writer = plant_multimesh_buffer_.ptrw();
    auto write_plant = [&](int i) {
        const auto& plant = snapshot.world.plants[static_cast<std::size_t>(i)];
        const float sx = std::max(0.02F, plant.crown_radius * 2.0F);
        const float sy = std::max(0.02F, plant.height);
        const float sz = sx;
        // Stable cosmetic rotation/variant; it never changes simulation state.
        const auto pattern = static_cast<std::uint32_t>((plant.id * 2654435761ULL) & 0xffffU);
        const float yaw = static_cast<float>(pattern) * (6.28318530718F / 65536.0F);
        const float c = std::cos(yaw);
        const float sn = std::sin(yaw);
        const float x = static_cast<float>(plant.position.x);
        const float y = static_cast<float>(plant.position.y);
        const float z = static_cast<float>(plant.position.z);
        const int base = i * 16;
        writer[base + 0] = c * sx;   writer[base + 1] = 0.0F; writer[base + 2] = sn * sz; writer[base + 3] = x;
        writer[base + 4] = 0.0F; writer[base + 5] = sy;   writer[base + 6] = 0.0F; writer[base + 7] = y;
        writer[base + 8] = -sn * sx; writer[base + 9] = 0.0F; writer[base + 10] = c * sz;  writer[base + 11] = z;
        writer[base + 12] = static_cast<float>(plant.species_id);
        writer[base + 13] = plant.foliage_fraction;
        writer[base + 14] = plant.stress;
        writer[base + 15] = static_cast<float>(pattern) / 65536.0F;
    };
    if (can_patch) {
        for (const auto& range : snapshot.diff.dirty_plant_ranges) {
            const int begin = std::clamp<int>(static_cast<int>(range.begin), 0, count);
            const int end = std::clamp<int>(static_cast<int>(range.end), begin, count);
            for (int i = begin; i < end; ++i) {
                write_plant(i);
            }
        }
    } else {
        for (int i = 0; i < count; ++i) {
            write_plant(i);
        }
    }
    packed_plant_snapshot_seq_ = snapshot.header.snapshot_seq;
    packed_plant_limit_ = max_instances;
    return plant_multimesh_buffer_;
}

godot::PackedFloat32Array EvolutionSimNode::build_creature_multimesh_buffer(int max_instances) {
    if (!current_frame_.current) {
        creature_multimesh_buffer_.resize(0);
        return creature_multimesh_buffer_;
    }
    const auto& snapshot = *current_frame_.current;
    const int count = std::min<int>(std::max(0, max_instances),
                                    static_cast<int>(snapshot.world.creatures.size()));
    if (packed_creature_snapshot_seq_ == snapshot.header.snapshot_seq &&
        packed_creature_limit_ == max_instances &&
        creature_multimesh_buffer_.size() == count * 16) {
        return creature_multimesh_buffer_;
    }

    static constexpr float palette[][3] = {
        {0.82F, 0.62F, 0.30F},
        {0.35F, 0.62F, 0.78F},
        {0.60F, 0.78F, 0.35F},
        {0.76F, 0.44F, 0.38F},
        {0.58F, 0.50F, 0.82F},
        {0.80F, 0.78F, 0.62F},
    };

    const bool can_patch =
        !snapshot.diff.full_refresh &&
        packed_creature_snapshot_seq_ != 0 &&
        packed_creature_limit_ == max_instances &&
        creature_multimesh_buffer_.size() == count * 16;
    if (!can_patch) {
        creature_multimesh_buffer_.resize(count * 16);
    }
    auto writer = creature_multimesh_buffer_.ptrw();
    auto write_creature = [&](int i) {
        const auto& creature = snapshot.world.creatures[static_cast<std::size_t>(i)];
        const float size = std::clamp(creature.visual_traits.size, 0.35F, 3.0F);
        float fx = static_cast<float>(creature.heading.x);
        float fz = static_cast<float>(creature.heading.z);
        const float len = std::sqrt(fx * fx + fz * fz);
        if (len > 0.0001F && std::isfinite(len)) {
            fx /= len;
            fz /= len;
        } else {
            fx = 1.0F;
            fz = 0.0F;
        }
        const float rx = fz;
        const float rz = -fx;
        const float sx = size * 0.9F;
        const float sy = size * 0.38F;
        const float sz = size * 0.55F;
        const float x = static_cast<float>(creature.position.x);
        const float y = static_cast<float>(creature.position.y) - creature.ground_clearance + size * 0.49F;
        const float z = static_cast<float>(creature.position.z);
        const int base = i * 16;
        writer[base + 0] = fx * sx; writer[base + 1] = 0.0F; writer[base + 2] = fz * sx; writer[base + 3] = x;
        writer[base + 4] = 0.0F;    writer[base + 5] = sy;   writer[base + 6] = 0.0F;    writer[base + 7] = y;
        writer[base + 8] = rx * sz; writer[base + 9] = 0.0F; writer[base + 10] = rz * sz; writer[base + 11] = z;

        const auto& color = palette[creature.species_id % (sizeof(palette) / sizeof(palette[0]))];
        const float vitality = std::clamp(0.35F +
                                              0.45F * static_cast<float>(creature.energy_fraction) +
                                              0.20F * static_cast<float>(creature.health_fraction),
                                          0.2F,
                                          1.0F);
        writer[base + 12] = color[0] * vitality;
        writer[base + 13] = color[1] * vitality;
        writer[base + 14] = color[2] * vitality;
        writer[base + 15] = 1.0F;
    };
    if (can_patch) {
        for (const auto& range : snapshot.diff.dirty_creature_ranges) {
            const int begin = std::clamp<int>(static_cast<int>(range.begin), 0, count);
            const int end = std::clamp<int>(static_cast<int>(range.end), begin, count);
            for (int i = begin; i < end; ++i) {
                write_creature(i);
            }
        }
    } else {
        for (int i = 0; i < count; ++i) {
            write_creature(i);
        }
    }
    packed_creature_snapshot_seq_ = snapshot.header.snapshot_seq;
    packed_creature_limit_ = max_instances;
    return creature_multimesh_buffer_;
}

godot::Dictionary EvolutionSimNode::get_creature_motion_state(int max_instances) const {
    // Append-only row: feet xyz, heading xz, velocity xz, growth, energy, health,
    // legacy species metadata (not appearance), diet, L/H/W, body family,
    // inherited RGB, density D, brain complexity C.
    static constexpr int kCreatureMotionStride = 21;
    godot::Dictionary out;
    godot::PackedInt64Array ids;
    godot::PackedFloat32Array state;
    out["stride"] = kCreatureMotionStride;
    // Synchronous tick_once probes use the same snapshot translation as runtime.
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    if (!current_frame_.current && !sim_) {
        out["snapshot_seq"] = 0;
        out["ids"] = ids;
        out["state"] = state;
        return out;
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    const int count = std::min<int>(std::max(0, max_instances),
                                    static_cast<int>(world.creatures.size()));
    ids.resize(count);
    state.resize(count * kCreatureMotionStride);
    auto id_writer = ids.ptrw();
    auto writer = state.ptrw();
    for (int i = 0; i < count; ++i) {
        const auto& creature = world.creatures[static_cast<std::size_t>(i)];
        id_writer[i] = static_cast<std::int64_t>(creature.id);
        float* row = writer + i * kCreatureMotionStride;
        row[0] = static_cast<float>(creature.position.x);
        row[1] = static_cast<float>(creature.position.y) - creature.ground_clearance;
        row[2] = static_cast<float>(creature.position.z);
        row[3] = static_cast<float>(creature.heading.x);
        row[4] = static_cast<float>(creature.heading.z);
        row[5] = static_cast<float>(creature.velocity.x);
        row[6] = static_cast<float>(creature.velocity.z);
        row[7] = std::clamp(creature.visual_traits.size, 0.35F, 3.0F);
        row[8] = static_cast<float>(creature.energy_fraction);
        row[9] = static_cast<float>(creature.health_fraction);
        row[10] = static_cast<float>(creature.species_id);
        row[11] = static_cast<float>(static_cast<int>(creature.diet));
        row[12] = creature.visual_traits.body_length;
        row[13] = creature.visual_traits.body_height;
        row[14] = creature.visual_traits.body_width;
        row[15] = static_cast<float>(creature.visual_traits.body_family);
        row[16] = creature.visual_traits.genome_color_r;
        row[17] = creature.visual_traits.genome_color_g;
        row[18] = creature.visual_traits.genome_color_b;
        row[19] = creature.visual_traits.density;
        row[20] = creature.visual_traits.brain_complexity;
    }
    out["snapshot_seq"] = current_frame_.current
        ? static_cast<std::int64_t>(current_frame_.current->header.snapshot_seq)
        : static_cast<std::int64_t>(sim_->tick_count() + 1);
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    out["sim_time"] = world.sim_time;
    out["ids"] = ids;
    out["state"] = state;
    return out;
}

godot::Dictionary EvolutionSimNode::get_current_snapshot_diff() const {
    godot::Dictionary out;
    if (!current_frame_.current) {
        out["has_snapshot"] = false;
        return out;
    }
    const auto& snapshot = *current_frame_.current;
    const auto& diff = snapshot.diff;
    out["has_snapshot"] = true;
    out["snapshot_seq"] = static_cast<std::int64_t>(snapshot.header.snapshot_seq);
    out["tick_count"] = static_cast<std::int64_t>(snapshot.header.tick);
    out["full_refresh"] = diff.full_refresh;

    auto pack_ranges = [](const std::vector<sim_api::DirtyRange>& ranges) {
        godot::PackedInt32Array packed;
        packed.resize(static_cast<int>(ranges.size() * 2));
        for (int i = 0; i < static_cast<int>(ranges.size()); ++i) {
            packed.set(i * 2, static_cast<std::int32_t>(ranges[static_cast<std::size_t>(i)].begin));
            packed.set(i * 2 + 1, static_cast<std::int32_t>(ranges[static_cast<std::size_t>(i)].end));
        }
        return packed;
    };
    auto pack_ids = [](const std::vector<sim_api::StableId>& ids) {
        godot::PackedInt64Array packed;
        packed.resize(static_cast<int>(ids.size()));
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            packed.set(i, static_cast<std::int64_t>(ids[static_cast<std::size_t>(i)]));
        }
        return packed;
    };

    out["dirty_creature_ranges"] = pack_ranges(diff.dirty_creature_ranges);
    out["dirty_plant_ranges"] = pack_ranges(diff.dirty_plant_ranges);
    out["spawned_creatures"] = pack_ids(diff.spawned_creatures);
    out["removed_creatures"] = pack_ids(diff.removed_creatures);
    out["spawned_plants"] = pack_ids(diff.spawned_plants);
    out["removed_plants"] = pack_ids(diff.removed_plants);
    return out;
}

godot::Dictionary EvolutionSimNode::get_current_render_hud() const {
    godot::Dictionary out;
    if (!current_frame_.current) {
        return out;
    }
    const auto& snapshot = *current_frame_.current;
    const auto& hud = snapshot.world.hud;
    out["tick_count"] = static_cast<std::int64_t>(snapshot.header.tick);
    out["sim_time"] = snapshot.header.sim_time_s;
    out["plant_count"] = hud.plant_count;
    out["creature_count"] = hud.creature_count;
    out["total_plant_energy"] = hud.total_plant_energy;
    out["total_creature_energy"] = hud.total_creature_energy;
    out["latest_frame_ms"] = hud.latest_frame_ms;
    out["p50_frame_ms"] = hud.p50_frame_ms;
    godot::PackedInt32Array species_counts;
    species_counts.resize(8);
    for (const auto& plant : snapshot.world.plants) {
        if (plant.species_id < 8) species_counts.set(plant.species_id, species_counts[plant.species_id] + 1);
    }
    out["plant_species_counts"] = species_counts;
    out["snapshot_seq"] = static_cast<std::int64_t>(snapshot.header.snapshot_seq);
    return out;
}

godot::Dictionary EvolutionSimNode::get_static_terrain() {
    const auto snapshot = sim().build_world_snapshot(sim_api::SnapshotConfig{
        .max_plants = 0,
        .max_creatures = 0,
        .include_terrain = true,
        .include_water = false,
        .include_biomes = false,
    });
    const auto& terrain = snapshot.terrain;
    godot::PackedFloat32Array heights;
    heights.resize(static_cast<int>(terrain.heights.size()));
    for (int i = 0; i < heights.size(); ++i) {
        heights.set(i, terrain.heights[static_cast<std::size_t>(i)]);
    }
    godot::Dictionary out;
    out["width"] = terrain.width;
    out["height"] = terrain.height;
    out["cell_size"] = terrain.cell_size;
    out["min_y"] = terrain.min_y;
    out["max_y"] = terrain.max_y;
    out["heights"] = heights;
    return out;
}

godot::Dictionary EvolutionSimNode::get_static_water() {
    const auto snapshot = sim().build_world_snapshot(sim_api::SnapshotConfig{
        .max_plants = 0,
        .max_creatures = 0,
        .include_terrain = false,
        .include_water = true,
        .include_biomes = false,
    });
    const auto& water = snapshot.water;
    godot::PackedFloat32Array depths;
    depths.resize(static_cast<int>(water.depths.size()));
    for (int i = 0; i < depths.size(); ++i) {
        depths.set(i, water.depths[static_cast<std::size_t>(i)]);
    }
    godot::Dictionary out;
    out["width"] = water.width;
    out["height"] = water.height;
    out["cell_size"] = water.cell_size;
    out["water_level"] = water.water_level;
    out["shore_band_max"] = water.shore_band_max;
    out["depths"] = depths;
    return out;
}

godot::Dictionary EvolutionSimNode::get_static_biomes() {
    const auto snapshot = sim().build_world_snapshot(sim_api::SnapshotConfig{
        .max_plants = 0,
        .max_creatures = 0,
        .include_terrain = false,
        .include_water = false,
        .include_biomes = true,
    });
    const auto& biomes = snapshot.biomes;
    godot::PackedInt32Array ids;
    ids.resize(static_cast<int>(biomes.biome_ids.size()));
    for (int i = 0; i < ids.size(); ++i) {
        ids.set(i, static_cast<std::int32_t>(biomes.biome_ids[static_cast<std::size_t>(i)]));
    }
    godot::Dictionary out;
    out["width"] = biomes.width;
    out["height"] = biomes.height;
    out["cell_size"] = biomes.cell_size;
    out["ids"] = ids;
    return out;
}

godot::Dictionary EvolutionSimNode::get_runtime_stats() const {
    godot::Dictionary out;
    if (!runtime_) {
        out["running"] = false;
        return out;
    }
    const auto stats = runtime_->stats();
    out["running"] = stats.running;
    out["paused"] = stats.paused;
    out["tick_count"] = static_cast<std::int64_t>(stats.tick_count);
    out["published_snapshots"] = static_cast<std::int64_t>(stats.published_snapshots);
    out["skipped_snapshots"] = static_cast<std::int64_t>(stats.skipped_snapshots);
    out["submitted_commands"] = static_cast<std::int64_t>(stats.submitted_commands);
    out["sim_time"] = stats.sim_time_s;
    return out;
}

void EvolutionSimNode::tick_once() {
    if (runtime_) {
        runtime_->step_one_tick();
        return;
    }
    sim().tick();
}

void EvolutionSimNode::set_time_scale(double scale) {
    if (!std::isfinite(scale) || scale < 0.0) {
        return;
    }
    time_scale_ = scale;
    if (runtime_) {
        return;
    }
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::SetTimeScale;
    command.amount = scale;
    (void)sim().submit_command(command);
}

double EvolutionSimNode::get_sim_time() const noexcept {
    if (runtime_) {
        return runtime_->stats().sim_time_s;
    }
    return sim_ ? sim_->time() : 0.0;
}

std::int64_t EvolutionSimNode::get_tick_count() const noexcept {
    if (runtime_) {
        return static_cast<std::int64_t>(runtime_->stats().tick_count);
    }
    return sim_ ? static_cast<std::int64_t>(sim_->tick_count()) : 0;
}

godot::Dictionary EvolutionSimNode::get_hud() {
    if (runtime_) {
        if (!current_frame_.current) {
            (void)runtime_->acquire_render_frame(current_frame_);
        }
        godot::Dictionary out;
        if (!current_frame_.current) {
            return out;
        }
        const auto& hud = current_frame_.current->world.hud;
        out["plant_count"] = hud.plant_count;
        out["creature_count"] = hud.creature_count;
        out["total_plant_energy"] = hud.total_plant_energy;
        out["total_creature_energy"] = hud.total_creature_energy;
        out["latest_frame_ms"] = hud.latest_frame_ms;
        out["p50_frame_ms"] = hud.p50_frame_ms;
        return out;
    }

    const auto hud = sim().latest_telemetry_summary();
    godot::Dictionary out;
    out["plant_count"] = hud.plant_count;
    out["creature_count"] = hud.creature_count;
    out["total_plant_energy"] = hud.total_plant_energy;
    out["total_creature_energy"] = hud.total_creature_energy;
    out["latest_frame_ms"] = hud.latest_frame_ms;
    out["p50_frame_ms"] = hud.p50_frame_ms;
    return out;
}

godot::Dictionary EvolutionSimNode::inspect_entity(std::int64_t stable_id) const {
    godot::Dictionary out;
    if (runtime_) {
        out["found"] = false;
        out["message"] = "deep inspection is asynchronous in product runtime";
        return out;
    }
    const auto inspection = sim().inspect_entity(static_cast<sim::EntityStableId>(stable_id));
    if (!inspection.has_value()) {
        out["found"] = false;
        return out;
    }

    out["found"] = true;
    out["id"] = static_cast<std::int64_t>(inspection->id);
    out["kind"] = static_cast<int>(inspection->kind);
    out["position"] = to_godot(inspection->position);
    out["velocity"] = to_godot(inspection->velocity);
    out["energy"] = inspection->energy;
    out["max_energy"] = inspection->max_energy;
    out["health"] = inspection->health;
    out["max_health"] = inspection->max_health;
    out["age"] = inspection->age;
    out["genome_id"] = static_cast<std::int64_t>(inspection->genome_id);
    out["species_id"] = static_cast<std::int32_t>(inspection->species_id);
    out["lineage_id"] = static_cast<std::int64_t>(inspection->lineage_id);
    out["diet"] = static_cast<int>(inspection->diet);
    out["name"] = godot::String(inspection->name.c_str());
    return out;
}

godot::PackedInt64Array EvolutionSimNode::query_entities(godot::Vector3 center,
                                                         double radius,
                                                         bool include_plants,
                                                         bool include_creatures) const {
    if (runtime_) {
        return {};
    }
    const auto ids = sim().query_entities(sim_api::QueryShape{.center = to_sim(center), .radius = radius},
                                          sim_api::QueryFilter{.include_plants = include_plants,
                                                               .include_creatures = include_creatures});
    godot::PackedInt64Array out;
    out.resize(static_cast<int>(ids.size()));
    for (int i = 0; i < out.size(); ++i) {
        out.set(i, static_cast<std::int64_t>(ids[static_cast<std::size_t>(i)]));
    }
    return out;
}

std::int64_t EvolutionSimNode::pick_nearest(godot::Vector3 origin,
                                            godot::Vector3 direction,
                                            double max_distance) const {
    if (runtime_) {
        return 0;
    }
    const auto picked = sim().pick_nearest(sim_api::PickRay{
        .origin = to_sim(origin),
        .direction = to_sim(direction),
        .max_distance = max_distance,
    });
    return picked.has_value() ? static_cast<std::int64_t>(*picked) : 0;
}

godot::Dictionary EvolutionSimNode::submit_command(const sim_api::SimCommand& command) {
    if (runtime_) {
        sim_api::ProductCommand product_command{};
        product_command.sim_command = command;
        switch (command.type) {
            case sim_api::SimCommandType::SpawnPlant:
                product_command.kind = sim_api::ProductCommandKind::SpawnPlant;
                break;
            case sim_api::SimCommandType::KillEntity:
                product_command.kind = sim_api::ProductCommandKind::KillEntity;
                break;
            case sim_api::SimCommandType::AddEnergy:
                product_command.kind = sim_api::ProductCommandKind::AddEnergy;
                break;
            case sim_api::SimCommandType::RemoveEnergy:
                product_command.kind = sim_api::ProductCommandKind::RemoveEnergy;
                break;
            case sim_api::SimCommandType::TagEntity:
                product_command.kind = sim_api::ProductCommandKind::TagEntity;
                break;
            default:
                product_command.kind = sim_api::ProductCommandKind::SelectEntity;
                break;
        }
        const auto sequence = runtime_->submit_command(product_command);
        godot::Dictionary out;
        out["ok"] = sequence != 0;
        out["code"] = 0;
        out["message"] = godot::String();
        out["sequence"] = static_cast<std::int64_t>(sequence);
        return out;
    }
    return result_to_dict(sim().submit_command(command));
}

godot::Dictionary EvolutionSimNode::spawn_plant(godot::Vector3 position,
                                                int species_id,
                                                double energy) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::SpawnPlant;
    command.world_position = to_sim(position);
    command.species_id = static_cast<std::uint32_t>(std::max(0, species_id));
    command.amount = energy;
    return submit_command(command);
}

godot::Dictionary EvolutionSimNode::kill_entity(std::int64_t stable_id) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::KillEntity;
    command.target = static_cast<sim::EntityStableId>(stable_id);
    return submit_command(command);
}

godot::Dictionary EvolutionSimNode::add_energy(std::int64_t stable_id, double amount) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::AddEnergy;
    command.target = static_cast<sim::EntityStableId>(stable_id);
    command.amount = amount;
    return submit_command(command);
}

godot::Dictionary EvolutionSimNode::remove_energy(std::int64_t stable_id, double amount) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::RemoveEnergy;
    command.target = static_cast<sim::EntityStableId>(stable_id);
    command.amount = amount;
    return submit_command(command);
}

godot::Dictionary EvolutionSimNode::select_entity(std::int64_t stable_id) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::SelectEntity;
    command.target = static_cast<sim::EntityStableId>(stable_id);
    return submit_command(command);
}

godot::Dictionary EvolutionSimNode::tag_entity(std::int64_t stable_id, godot::String tag) {
    sim_api::SimCommand command{};
    command.type = sim_api::SimCommandType::TagEntity;
    command.target = static_cast<sim::EntityStableId>(stable_id);
    command.tag = tag.utf8().get_data();
    return submit_command(command);
}

}  // namespace evolution::godot_extension
