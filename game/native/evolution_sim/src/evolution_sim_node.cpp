#include "evolution/godot_extension/evolution_sim_node.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/aabb.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/vector3i.hpp>

#include "evolution/sim/environment/canopy_gi.h"
#include "evolution/sim/job_system.h"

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

    godot::ClassDB::bind_method(D_METHOD("reset_sim", "worker_count", "serial_jobs"),
                                &EvolutionSimNode::reset_sim,
                                DEFVAL(0),
                                DEFVAL(false));
    godot::ClassDB::bind_method(D_METHOD("set_scenario_overrides", "overrides"),
                                &EvolutionSimNode::set_scenario_overrides);
    godot::ClassDB::bind_method(D_METHOD("set_scenario_name", "scenario_name"),
                                &EvolutionSimNode::set_scenario_name);
    godot::ClassDB::bind_method(D_METHOD("set_telemetry_profile", "profile"),
                                &EvolutionSimNode::set_telemetry_profile);
    godot::ClassDB::bind_method(D_METHOD("tick_once"), &EvolutionSimNode::tick_once);
    godot::ClassDB::bind_method(D_METHOD("start_product_runtime"), &EvolutionSimNode::start_product_runtime);
    godot::ClassDB::bind_method(D_METHOD("stop_product_runtime"), &EvolutionSimNode::stop_product_runtime);
    godot::ClassDB::bind_method(D_METHOD("poll_render_snapshot"), &EvolutionSimNode::poll_render_snapshot);
    godot::ClassDB::bind_method(D_METHOD("get_plant_render_state", "max_instances"),
                                &EvolutionSimNode::get_plant_render_state,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_flora_v3_trait_state", "max_instances"),
                                &EvolutionSimNode::get_flora_v3_trait_state, DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_canopy_gi_state", "sun_elevation_sin"),
                                &EvolutionSimNode::get_canopy_gi_state);
    godot::ClassDB::bind_method(D_METHOD("prepare_flora_trait_pages", "ids", "positions", "texels", "texel_width", "restart"),
                                &EvolutionSimNode::prepare_flora_trait_pages);
    godot::ClassDB::bind_method(D_METHOD("pack_flora_diorama_tiles", "positions", "rows", "texel_width", "cell_metres",
                                         "tile_metres", "row_slots", "previous_choices"),
                                &EvolutionSimNode::pack_flora_diorama_tiles, DEFVAL(godot::PackedInt32Array{}));
    godot::ClassDB::bind_method(D_METHOD("get_flora_trait_state", "max_instances"),
                                &EvolutionSimNode::get_flora_trait_state,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_creature_motion_state", "max_instances"),
                                &EvolutionSimNode::get_creature_motion_state,
                                DEFVAL(50000));
    godot::ClassDB::bind_method(D_METHOD("get_visual_truth_snapshot"), &EvolutionSimNode::get_visual_truth_snapshot);
    godot::ClassDB::bind_method(D_METHOD("probe_visual_truth_field", "id", "plant", "field", "value"), &EvolutionSimNode::probe_visual_truth_field);
    godot::ClassDB::bind_method(D_METHOD("get_current_snapshot_diff"),
                                &EvolutionSimNode::get_current_snapshot_diff);
    godot::ClassDB::bind_method(D_METHOD("get_current_render_hud"),
                                &EvolutionSimNode::get_current_render_hud);
    godot::ClassDB::bind_method(D_METHOD("get_soil_section"), &EvolutionSimNode::get_soil_section);
    godot::ClassDB::bind_method(D_METHOD("get_scent_overlay"), &EvolutionSimNode::get_scent_overlay);
    godot::ClassDB::bind_method(D_METHOD("get_static_terrain"), &EvolutionSimNode::get_static_terrain);
    godot::ClassDB::bind_method(D_METHOD("get_static_water"), &EvolutionSimNode::get_static_water);
    godot::ClassDB::bind_method(D_METHOD("get_static_biomes"), &EvolutionSimNode::get_static_biomes);
    godot::ClassDB::bind_method(D_METHOD("get_runtime_stats"), &EvolutionSimNode::get_runtime_stats);
    godot::ClassDB::bind_method(D_METHOD("set_paused", "paused"), &EvolutionSimNode::set_paused);
    godot::ClassDB::bind_method(D_METHOD("is_paused"), &EvolutionSimNode::is_paused);
    godot::ClassDB::bind_method(D_METHOD("get_sim_time"), &EvolutionSimNode::get_sim_time);
    godot::ClassDB::bind_method(D_METHOD("get_tick_count"), &EvolutionSimNode::get_tick_count);

    godot::ClassDB::bind_method(D_METHOD("get_hud"), &EvolutionSimNode::get_hud);
    godot::ClassDB::bind_method(D_METHOD("inspect_entity", "stable_id"),
                                &EvolutionSimNode::inspect_entity);
    godot::ClassDB::bind_method(D_METHOD("inspect_brain", "stable_id"),
                                &EvolutionSimNode::inspect_brain);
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

void EvolutionSimNode::reset_sim(int worker_count, bool serial_jobs) {
    stop_product_runtime();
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

void EvolutionSimNode::set_scenario_overrides(const godot::PackedStringArray& overrides) {
    config_.raw_overrides.clear();
    for (std::int64_t i = 0; i < overrides.size(); ++i) {
        const std::string item = overrides[i].utf8().get_data();
        const auto eq = item.find('=');
        if (eq == std::string::npos || eq == 0) {
            continue;
        }
        config_.raw_overrides.push_back({item.substr(0, eq), item.substr(eq + 1), "viewer"});
    }
}

void EvolutionSimNode::set_telemetry_profile(const godot::String& profile) {
    const sim::TelemetryProfile parsed = telemetry_profile_from_string(profile);
    config_.telemetry_profile = parsed;
    config_.telemetry_enabled = parsed != sim::TelemetryProfile::Off;
    if (runtime_) {
        stop_product_runtime();
    }
    canopy_gi_commit_.reset();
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
    stop_product_runtime();
    sim_.reset();

    sim_api::ProductTimePolicy policy{};
    policy.start_paused = paused_;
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
    plant_ids_.resize(0);
    flora_trait_commit_ = {};
    canopy_gi_commit_.reset();
    canopy_gi_jobs_.reset();
}

bool EvolutionSimNode::poll_render_snapshot() {
    if (!runtime_) {
        current_frame_ = {};
        return false;
    }
    const double presentation_time = runtime_->stats().sim_time_s;
    return runtime_->acquire_render_frame(current_frame_, presentation_time);
}

godot::Dictionary EvolutionSimNode::get_canopy_gi_state(double sun_elevation_sin) {
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot(sim_api::SnapshotConfig{
            .max_plants = 0, .max_creatures = 0,
            .include_terrain = false, .include_water = false, .include_biomes = false,
        });
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    if (!world.canopy_optics || !std::isfinite(sun_elevation_sin)) {
        godot::Dictionary out;
        out["valid"] = false;
        return out;
    }
    const auto& optics = *world.canopy_optics;
    constexpr int kSunBins = 128;
    const int sun_bin = static_cast<int>(std::lround(kSunBins * std::clamp(sun_elevation_sin, 0.0, 1.0)));
    if (canopy_gi_commit_ && canopy_gi_commit_->tick == optics.commit_tick && canopy_gi_commit_->sun_bin == sun_bin) {
        return canopy_gi_commit_->textures;
    }

    const int width = (optics.width + 1) / 2;
    const int depth = (optics.depth + 1) / 2;
    const auto cells = static_cast<std::size_t>(width) * depth;
    using sim::canopy_gi::Texel;
    std::vector<Texel> ground_down(cells), ground_up(cells), mid_down(cells);
    if (!canopy_gi_jobs_ && cells >= 1024) {
        canopy_gi_jobs_ = std::make_unique<sim::JobSystem>();
    }
    sim::canopy_gi::solve_grid(optics, world.landscape.soil_linear_rgb, double(sun_bin) / kSunBins,
                              ground_down, ground_up, mid_down, canopy_gi_jobs_.get());

    const auto to_rgba_half = [width, depth](const std::vector<Texel>& texels) {
        godot::PackedByteArray bytes;
        bytes.resize(texels.size() * sizeof(Texel));
        std::memcpy(bytes.ptrw(), texels.data(), bytes.size());
        auto image = godot::Image::create_from_data(width, depth, false, godot::Image::FORMAT_RGBAF, bytes);
        image->convert(godot::Image::FORMAT_RGBAH);
        return image->get_data();
    };
    godot::PackedByteArray herbs;
    herbs.resize(optics.herb_area.size() * sizeof(float));
    std::memcpy(herbs.ptrw(), optics.herb_area.data(), herbs.size());
    godot::Dictionary out;
    out["valid"] = true;
    out["commit_tick"] = static_cast<std::int64_t>(optics.commit_tick);
    out["sun_bin"] = sun_bin;
    out["width"] = width;
    out["depth"] = depth;
    out["cell_m"] = 2.0 * optics.cell_m;
    out["ground_down_rgb"] = to_rgba_half(ground_down);
    out["ground_up_rgb"] = to_rgba_half(ground_up);
    out["mid_down_rgb"] = to_rgba_half(mid_down);
    out["herb_cover"] = herbs;
    out["herb_width"] = optics.width;
    out["herb_depth"] = optics.depth;
    out["mid_height_m"] = sim::canopy_gi::kMidHeightM;
    out.make_read_only();
    canopy_gi_commit_ = CanopyGiCommit{optics.commit_tick, sun_bin, out};
    return out;
}

godot::Dictionary EvolutionSimNode::get_plant_render_state(int max_instances) {
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    const auto sequence = current_frame_.current
        ? current_frame_.current->header.snapshot_seq : world.tick_count + 1;
    return pack_plants(world, sequence, max_instances, plant_multimesh_buffer_, plant_ids_);
}

godot::Dictionary EvolutionSimNode::prepare_flora_trait_pages(const godot::PackedInt64Array& ids,
                                                              const godot::PackedFloat32Array& positions,
                                                              const godot::PackedFloat32Array& texels,
                                                              int texel_width, bool restart) {
    auto& committed = flora_trait_commit_;
    godot::Dictionary out;
    const auto count = static_cast<std::size_t>(ids.size());
    if ((texel_width != 6 && texel_width != 11) || count == 0 ||
        positions.size() != ids.size() * 3 || texels.size() != ids.size() * 4 * texel_width) {
        committed.ids = {};
        committed.positions = {};
        committed.texels = {};
        return out;
    }

    const bool new_schema = texel_width != committed.texel_width;
    const auto view = [](const auto& pack) {
        return std::span(pack.ptr(), static_cast<std::size_t>(pack.size()));
    };
    const FloraTraitRows previous = restart || new_schema ? FloraTraitRows{} :
        FloraTraitRows{view(committed.ids), view(committed.positions), view(committed.texels)};
    const FloraTraitRows next{view(ids), view(positions), view(texels)};
    const auto change = flora_trait_change(previous, next);
    out["change"] = static_cast<int>(change);
    if (change == FloraTraitChange::none) return out;

    std::size_t capacity = new_schema ? kFloraRowSlots : committed.capacity;
    while (capacity < count) capacity *= 2;
    const std::size_t row_bytes = 4 * static_cast<std::size_t>(texel_width) * sizeof(float);
    const auto page_bytes = static_cast<std::int64_t>(capacity * row_bytes);
    godot::PackedByteArray prev_bytes;
    godot::PackedByteArray curr_bytes;
    prev_bytes.resize(page_bytes);
    curr_bytes.resize(page_bytes);
    write_flora_trait_pages(previous, next, row_bytes, capacity, change, prev_bytes.ptrw(), curr_bytes.ptrw());

    out["capacity"] = static_cast<std::int64_t>(capacity);
    out["restart"] = previous.ids.empty();
    out["prev_bytes"] = prev_bytes;
    out["curr_bytes"] = curr_bytes;
    committed = {ids, positions, texels, texel_width, capacity};
    return out;
}

godot::Dictionary EvolutionSimNode::pack_flora_diorama_tiles(const godot::PackedFloat32Array& positions,
                                                             const godot::PackedFloat32Array& rows, int texel_width,
                                                             double cell_metres, double tile_metres,
                                                             int row_slots,
                                                             const godot::PackedInt32Array& previous_choices) const {
    FloraDioramaPack& pack = diorama_pack_;
    const auto row_count = static_cast<std::size_t>(positions.size() / 3);
    const bool ok = pack_flora_diorama(positions.ptr(), row_count, rows.ptr(), static_cast<std::size_t>(rows.size()),
                                       texel_width, cell_metres, tile_metres, row_slots, pack,
                                       {previous_choices.ptr(), static_cast<std::size_t>(previous_choices.size())});
    godot::PackedInt32Array choices;
    godot::TypedArray<godot::Vector3i> keys;
    godot::Array buffers;
    godot::Array aabbs;
    const bool tiles_changed = ok && !pack.keys.empty();
    if (ok && !tiles_changed && row_count > 0) {
        choices = previous_choices;
    } else if (tiles_changed) {
        choices.resize(static_cast<std::int64_t>(pack.choices.size()));
        std::copy(pack.choices.begin(), pack.choices.end(), choices.ptrw());
        for (std::size_t k = 0; k < pack.keys.size(); ++k) {
            const auto& key = pack.keys[k];
            keys.push_back(godot::Vector3i(key[0], key[1], key[2]));
            godot::PackedFloat32Array buffer;
            const std::size_t begin = 16 * static_cast<std::size_t>(pack.offsets[k]);
            const std::size_t end = 16 * static_cast<std::size_t>(pack.offsets[k + 1]);
            buffer.resize(static_cast<std::int64_t>(end - begin));
            std::copy(pack.buffer.begin() + static_cast<std::ptrdiff_t>(begin),
                      pack.buffer.begin() + static_cast<std::ptrdiff_t>(end), buffer.ptrw());
            buffers.push_back(buffer);
            const auto& box = pack.aabbs[k];
            aabbs.push_back(godot::AABB(godot::Vector3(box[0], box[1], box[2]), godot::Vector3(box[3], box[4], box[5])));
        }
    }
    godot::Dictionary out;
    out["tiles_changed"] = tiles_changed;
    out["choices"] = choices;
    out["keys"] = keys;
    out["buffers"] = buffers;
    out["aabbs"] = aabbs;
    return out;
}

godot::Dictionary EvolutionSimNode::get_flora_trait_state(int max_instances) const {
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    static_assert(sizeof(sim_api::PlantMorphology) == 24 * sizeof(float));
    const int count = std::min<int>(std::max(0, max_instances), static_cast<int>(world.flora_v2_plants.size()));
    godot::PackedInt64Array ids;
    godot::PackedFloat32Array positions;
    godot::PackedFloat32Array texels;
    ids.resize(count);
    positions.resize(count * 3);
    texels.resize(count * 24);
    for (int i = 0; i < count; ++i) {
        const auto& plant = world.flora_v2_plants[static_cast<std::size_t>(i)];
        ids.ptrw()[i] = static_cast<std::int64_t>(plant.id);
        positions.ptrw()[3 * i] = static_cast<float>(plant.position.x);
        positions.ptrw()[3 * i + 1] = static_cast<float>(plant.position.y);
        positions.ptrw()[3 * i + 2] = static_cast<float>(plant.position.z);
        std::memcpy(texels.ptrw() + 24 * i, &plant.morphology, sizeof(sim_api::PlantMorphology));
    }
    const auto packed = [](const std::vector<float>& values) {
        godot::PackedFloat32Array out;
        out.resize(static_cast<std::int64_t>(values.size()));
        if (!values.empty()) std::memcpy(out.ptrw(), values.data(), values.size() * sizeof(float));
        return out;
    };
    const auto& field = world.landscape;
    godot::Dictionary out;
    out["ids"] = ids;
    out["positions"] = positions;
    out["texels"] = texels;
    out["texel_width"] = 6;
    out["landscape_width"] = field.width;
    out["landscape_depth"] = field.depth;
    out["landscape_cell_size"] = field.cell_size;
    out["humus"] = packed(field.humus);
    out["soil_moisture"] = packed(field.soil_moisture);
    out["compaction_trail"] = packed(field.compaction_trail);
    out["canopy_shade"] = packed(field.canopy_shade);
    out["soil_linear_rgb"] = packed(field.soil_linear_rgb);
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    return out;
}

godot::Dictionary EvolutionSimNode::get_flora_v3_trait_state(int max_instances) const {
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    constexpr int kFloats = 44;
    static_assert(sizeof(sim_api::PlantMorphologyV3) == kFloats * sizeof(float));
    const int count = std::min<int>(std::max(0, max_instances), static_cast<int>(world.flora_v3_plants.size()));
    godot::PackedInt64Array ids;
    godot::PackedFloat32Array positions;
    godot::PackedFloat32Array texels;
    ids.resize(count);
    positions.resize(count * 3);
    texels.resize(count * kFloats);
    auto* id_writer = ids.ptrw();
    auto* position_writer = positions.ptrw();
    auto* texel_writer = texels.ptrw();
    for (int i = 0; i < count; ++i) {
        const auto& plant = world.flora_v3_plants[static_cast<std::size_t>(i)];
        id_writer[i] = static_cast<std::int64_t>(plant.id);
        position_writer[3 * i] = static_cast<float>(plant.position.x);
        position_writer[3 * i + 1] = static_cast<float>(plant.position.y);
        position_writer[3 * i + 2] = static_cast<float>(plant.position.z);
        std::memcpy(texel_writer + kFloats * i, &plant.morphology, sizeof(sim_api::PlantMorphologyV3));
    }
    const auto packed = [](const std::vector<float>& values) {
        godot::PackedFloat32Array out;
        out.resize(static_cast<std::int64_t>(values.size()));
        if (!values.empty()) std::memcpy(out.ptrw(), values.data(), values.size() * sizeof(float));
        return out;
    };
    const auto& field = world.landscape;
    godot::Dictionary out;
    out["schema_version"] = 3;
    out["texel_width"] = 11;
    out["ids"] = ids;
    out["positions"] = positions;
    out["texels"] = texels;
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    out["landscape_width"] = field.width;
    out["landscape_depth"] = field.depth;
    out["landscape_cell_size"] = field.cell_size;
    out["humus"] = packed(field.humus);
    out["soil_moisture"] = packed(field.soil_moisture);
    out["compaction_trail"] = packed(field.compaction_trail);
    out["canopy_shade"] = packed(field.canopy_shade);
    out["soil_linear_rgb"] = packed(field.soil_linear_rgb);
    return out;
}

godot::Dictionary EvolutionSimNode::pack_plants(const sim_api::WorldSnapshot& world,
                                                std::uint64_t sequence, int max_instances,
                                                godot::PackedFloat32Array& buffer,
                                                godot::PackedInt64Array& ids) {
    const int count = std::min<int>(std::max(0, max_instances),
                                    static_cast<int>(world.plants.size()));
    buffer.resize(count * 16);
    ids.resize(count);
    auto* writer = buffer.ptrw();
    auto* id_writer = ids.ptrw();
    for (int i = 0; i < count; ++i) {
        const auto& plant = world.plants[static_cast<std::size_t>(i)];
        id_writer[i] = static_cast<std::int64_t>(plant.id);
        const float sx = std::max(0.02F, plant.crown_radius * 2.0F);
        const float sy = std::max(0.02F, plant.height);
        // AMBIENT: identity selects art orientation/variant, never state tint.
        const auto pattern = static_cast<std::uint32_t>((plant.id * 2654435761ULL) & 0xffffU);
        const float yaw = static_cast<float>(pattern) * (6.28318530718F / 65536.0F);
        const float c = std::cos(yaw);
        const float sn = std::sin(yaw);
        float* row = writer + i * 16;
        row[0] = c * sx; row[1] = 0.0F; row[2] = sn * sx; row[3] = static_cast<float>(plant.position.x);
        row[4] = 0.0F; row[5] = sy; row[6] = 0.0F; row[7] = static_cast<float>(plant.position.y);
        row[8] = -sn * sx; row[9] = 0.0F; row[10] = c * sx; row[11] = static_cast<float>(plant.position.z);
        row[12] = static_cast<float>(plant.species_id);
        row[13] = plant.foliage_fraction;
        row[14] = plant.stress;
        row[15] = static_cast<float>(pattern) / 65536.0F;
    }
    godot::Dictionary out;
    out["ids"] = ids;
    out["buffer"] = buffer;
    out["snapshot_seq"] = static_cast<std::int64_t>(sequence);
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    return out;
}

godot::Dictionary EvolutionSimNode::get_creature_motion_state(int max_instances) const {
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    const auto sequence = current_frame_.current ? current_frame_.current->header.snapshot_seq : world.tick_count + 1;
    return pack_creatures(world, sequence, max_instances);
}

godot::Dictionary EvolutionSimNode::pack_creatures(const sim_api::WorldSnapshot& world,
                                                   std::uint64_t sequence, int max_instances) {
    // Appended dimensions preserve the field offsets consumed by the GDScript renderer.
    static constexpr int kCreatureMotionStride = 33;
    godot::Dictionary out;
    godot::PackedInt64Array ids;
    godot::PackedFloat32Array state;
    out["stride"] = kCreatureMotionStride;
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
        row[21] = creature.infection_load;
        row[22] = creature.immune_investment;
        row[23] = creature.visual_traits.shell_thickness_m;
        row[24] = creature.visual_traits.limb_radius_m;
        row[25] = creature.visual_traits.mouth_diameter_m;
        row[26] = creature.visual_traits.eye_diameter_m;
        row[27] = creature.visual_traits.reserve_volume_m3;
        row[28] = creature.visual_traits.brood_volume_m3;
        // RawOpticsV1: stripe-mean linear coat and stripe contrast; zeros when optics are off.
        row[29] = creature.visual_traits.linear_coat_rgb[0];
        row[30] = creature.visual_traits.linear_coat_rgb[1];
        row[31] = creature.visual_traits.linear_coat_rgb[2];
        row[32] = creature.visual_traits.stripe_contrast;
    }
    out["snapshot_seq"] = static_cast<std::int64_t>(sequence);
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    out["sim_time"] = world.sim_time;
    out["ids"] = ids;
    out["state"] = state;
    return out;
}

godot::Dictionary EvolutionSimNode::get_visual_truth_snapshot() const {
    // Opt-in diagnostic export: independent raw fields, never used by the normal frame loop.
    sim_api::WorldSnapshot synchronous;
    if (!current_frame_.current && sim_) {
        synchronous = sim_->build_world_snapshot();
    }
    const auto& world = current_frame_.current ? current_frame_.current->world : synchronous;
    return truth_reference(world);
}

godot::Dictionary EvolutionSimNode::truth_reference(const sim_api::WorldSnapshot& world) {
    godot::Array creatures;
    godot::Array plants;
    for (const auto& creature : world.creatures) {
        godot::Dictionary row;
        row["id"] = static_cast<std::int64_t>(creature.id);
        row["position"] = to_godot(creature.position);
        row["position_x"] = creature.position.x;
        row["position_y"] = creature.position.y;
        row["position_z"] = creature.position.z;
        row["heading_x"] = creature.heading.x;
        row["heading_z"] = creature.heading.z;
        row["heading"] = to_godot(creature.heading);
        row["velocity"] = to_godot(creature.velocity);
        row["ground_clearance"] = creature.ground_clearance;
        row["energy_fraction"] = creature.energy_fraction;
        row["health_fraction"] = creature.health_fraction;
        row["infection_load"] = creature.infection_load;
        row["immune_investment"] = creature.immune_investment;
        row["genome_id"] = static_cast<std::int64_t>(creature.genome_id);
        row["species_id"] = creature.species_id;
        row["diet"] = static_cast<int>(creature.diet);
        const auto& visual = creature.visual_traits;
        row["body_family"] = visual.body_family;
        row["size"] = visual.size;
        row["limb_count_hint"] = visual.limb_count_hint;
        row["pattern_seed"] = visual.pattern_seed;
        row["diet_visual_class"] = visual.diet_visual_class;
        row["species_visual_class"] = visual.species_visual_class;
        row["body_length"] = visual.body_length;
        row["body_height"] = visual.body_height;
        row["body_width"] = visual.body_width;
        row["shell_thickness_m"] = visual.shell_thickness_m;
        row["limb_radius_m"] = visual.limb_radius_m;
        row["mouth_diameter_m"] = visual.mouth_diameter_m;
        row["eye_diameter_m"] = visual.eye_diameter_m;
        row["reserve_volume_m3"] = visual.reserve_volume_m3;
        row["brood_volume_m3"] = visual.brood_volume_m3;
        row["genome_color_r"] = visual.genome_color_r;
        row["genome_color_g"] = visual.genome_color_g;
        row["genome_color_b"] = visual.genome_color_b;
        row["density"] = visual.density;
        row["brain_complexity"] = visual.brain_complexity;
        row["generation"] = visual.generation;
        row["segment_count"] = visual.segment_count;
        row["leg_pairs"] = visual.leg_pairs;
        row["hip_height"] = visual.hip_height;
        row["neck_length"] = visual.neck_length;
        row["tail_length"] = visual.tail_length;
        row["armour"] = visual.armour;
        row["mouth"] = visual.mouth;
        godot::Array segments;
        for (const auto& segment : visual.segments) {
            godot::Dictionary part;
            part["length"] = segment.length;
            part["girth"] = segment.girth;
            part["legs"] = segment.legs;
            part["leg_length"] = segment.leg_length;
            part["leg_thickness"] = segment.leg_thickness;
            segments.push_back(part);
        }
        row["segments"] = segments;
        creatures.push_back(row);
    }
    for (const auto& plant : world.plants) {
        godot::Dictionary row;
        row["id"] = static_cast<std::int64_t>(plant.id);
        row["position"] = to_godot(plant.position);
        row["position_x"] = plant.position.x;
        row["position_y"] = plant.position.y;
        row["position_z"] = plant.position.z;
        row["radius"] = plant.radius;
        row["energy_fraction"] = plant.energy_fraction;
        row["species_id"] = plant.species_id;
        row["height"] = plant.height;
        row["crown_radius"] = plant.crown_radius;
        row["foliage_fraction"] = plant.foliage_fraction;
        row["development"] = plant.development;
        row["stress"] = plant.stress;
        row["zone"] = static_cast<int>(plant.zone);
        row["archetype"] = plant.visual_traits.archetype;
        row["scale"] = plant.visual_traits.scale;
        row["biome"] = plant.visual_traits.biome;
        row["water_zone"] = plant.visual_traits.water_zone;
        plants.push_back(row);
    }
    godot::Dictionary out;
    out["tick_count"] = static_cast<std::int64_t>(world.tick_count);
    out["sim_time"] = world.sim_time;
    out["creatures"] = creatures;
    out["plants"] = plants;
    return out;
}

godot::Dictionary EvolutionSimNode::probe_visual_truth_field(std::int64_t id, bool plant_kind,
                                                           const godot::String& field, double value) const {
    // Mutate a private snapshot copy only; exercise the exact product packers without ECS access.
    sim_api::WorldSnapshot world = current_frame_.current ? current_frame_.current->world
        : (sim_ ? sim_->build_world_snapshot() : sim_api::WorldSnapshot{});
    const std::string name = field.utf8().get_data();
    bool changed = false;
    if (plant_kind) {
        for (auto& plant : world.plants) {
            if (plant.id != static_cast<sim::EntityStableId>(id)) continue;
            if (name == "position_x") { plant.position.x = static_cast<decltype(plant.position.x)>(value); changed = true; }
            else if (name == "position_y") { plant.position.y = static_cast<decltype(plant.position.y)>(value); changed = true; }
            else if (name == "position_z") { plant.position.z = static_cast<decltype(plant.position.z)>(value); changed = true; }
            else if (name == "radius") { plant.radius = static_cast<decltype(plant.radius)>(value); changed = true; }
            else if (name == "energy_fraction") { plant.energy_fraction = static_cast<decltype(plant.energy_fraction)>(value); changed = true; }
            else if (name == "height") { plant.height = static_cast<decltype(plant.height)>(value); changed = true; }
            else if (name == "crown_radius") { plant.crown_radius = static_cast<decltype(plant.crown_radius)>(value); changed = true; }
            else if (name == "foliage_fraction") { plant.foliage_fraction = static_cast<decltype(plant.foliage_fraction)>(value); changed = true; }
            else if (name == "development") { plant.development = static_cast<decltype(plant.development)>(value); changed = true; }
            else if (name == "stress") { plant.stress = static_cast<decltype(plant.stress)>(value); changed = true; }
            else if (name == "species_id") { plant.species_id = static_cast<decltype(plant.species_id)>(value); changed = true; }
            break;
        }
    } else {
        for (auto& creature : world.creatures) {
            if (creature.id != static_cast<sim::EntityStableId>(id)) continue;
            if (name == "position_x") { creature.position.x = static_cast<decltype(creature.position.x)>(value); changed = true; }
            else if (name == "position_y") { creature.position.y = static_cast<decltype(creature.position.y)>(value); changed = true; }
            else if (name == "position_z") { creature.position.z = static_cast<decltype(creature.position.z)>(value); changed = true; }
            else if (name == "heading_x") { creature.heading.x = static_cast<decltype(creature.heading.x)>(value); changed = true; }
            else if (name == "heading_y") { creature.heading.y = static_cast<decltype(creature.heading.y)>(value); changed = true; }
            else if (name == "heading_z") { creature.heading.z = static_cast<decltype(creature.heading.z)>(value); changed = true; }
            else if (name == "velocity_x") { creature.velocity.x = static_cast<decltype(creature.velocity.x)>(value); changed = true; }
            else if (name == "velocity_y") { creature.velocity.y = static_cast<decltype(creature.velocity.y)>(value); changed = true; }
            else if (name == "velocity_z") { creature.velocity.z = static_cast<decltype(creature.velocity.z)>(value); changed = true; }
            else if (name == "energy_fraction") { creature.energy_fraction = static_cast<decltype(creature.energy_fraction)>(value); changed = true; }
            else if (name == "health_fraction") { creature.health_fraction = static_cast<decltype(creature.health_fraction)>(value); changed = true; }
            else if (name == "infection_load") { creature.infection_load = static_cast<float>(value); changed = true; }
            else if (name == "immune_investment") { creature.immune_investment = static_cast<float>(value); changed = true; }
            else if (name == "genome_id") { creature.genome_id = static_cast<decltype(creature.genome_id)>(value); changed = true; }
            else if (name == "species_id") { creature.species_id = static_cast<decltype(creature.species_id)>(value); changed = true; }
            else if (name == "diet") { creature.diet = static_cast<decltype(creature.diet)>(value); changed = true; }
            else if (name == "size") { creature.visual_traits.size = static_cast<decltype(creature.visual_traits.size)>(value); changed = true; }
            else if (name == "body_length") { creature.visual_traits.body_length = static_cast<decltype(creature.visual_traits.body_length)>(value); changed = true; }
            else if (name == "body_height") { creature.visual_traits.body_height = static_cast<decltype(creature.visual_traits.body_height)>(value); changed = true; }
            else if (name == "body_width") { creature.visual_traits.body_width = static_cast<decltype(creature.visual_traits.body_width)>(value); changed = true; }
            else if (name == "body_family") { creature.visual_traits.body_family = static_cast<decltype(creature.visual_traits.body_family)>(value); changed = true; }
            else if (name == "genome_color_r") { creature.visual_traits.genome_color_r = static_cast<decltype(creature.visual_traits.genome_color_r)>(value); changed = true; }
            else if (name == "genome_color_g") { creature.visual_traits.genome_color_g = static_cast<decltype(creature.visual_traits.genome_color_g)>(value); changed = true; }
            else if (name == "genome_color_b") { creature.visual_traits.genome_color_b = static_cast<decltype(creature.visual_traits.genome_color_b)>(value); changed = true; }
            else if (name == "density") { creature.visual_traits.density = static_cast<decltype(creature.visual_traits.density)>(value); changed = true; }
            else if (name == "brain_complexity") { creature.visual_traits.brain_complexity = static_cast<decltype(creature.visual_traits.brain_complexity)>(value); changed = true; }
            else if (name == "generation") { creature.visual_traits.generation = static_cast<decltype(creature.visual_traits.generation)>(value); changed = true; }
            else if (name == "segment_count") { creature.visual_traits.segment_count = static_cast<decltype(creature.visual_traits.segment_count)>(value); changed = true; }
            else if (name == "leg_pairs") { creature.visual_traits.leg_pairs = static_cast<decltype(creature.visual_traits.leg_pairs)>(value); changed = true; }
            else if (name == "hip_height") { creature.visual_traits.hip_height = static_cast<decltype(creature.visual_traits.hip_height)>(value); changed = true; }
            else if (name == "neck_length") { creature.visual_traits.neck_length = static_cast<decltype(creature.visual_traits.neck_length)>(value); changed = true; }
            else if (name == "tail_length") { creature.visual_traits.tail_length = static_cast<decltype(creature.visual_traits.tail_length)>(value); changed = true; }
            else if (name == "armour") { creature.visual_traits.armour = static_cast<decltype(creature.visual_traits.armour)>(value); changed = true; }
            else if (name == "mouth") { creature.visual_traits.mouth = static_cast<decltype(creature.visual_traits.mouth)>(value); changed = true; }
            break;
        }
    }
    godot::Dictionary out;
    out["ok"] = changed;
    if (!changed) return out;
    godot::PackedFloat32Array buffer;
    godot::PackedInt64Array ids;
    out["reference"] = truth_reference(world);
    out["creatures"] = pack_creatures(world, 1, 50000);
    out["plants"] = pack_plants(world, 1, 50000, buffer, ids);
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
    out["solar_phase"] = hud.solar_phase;
    out["daylight"] = hud.daylight;
    godot::PackedInt32Array species_counts;
    species_counts.resize(8);
    for (const auto& plant : snapshot.world.plants) {
        if (plant.species_id < 8) species_counts.set(plant.species_id, species_counts[plant.species_id] + 1);
    }
    out["plant_species_counts"] = species_counts;
    out["snapshot_seq"] = static_cast<std::int64_t>(snapshot.header.snapshot_seq);
    return out;
}

godot::Dictionary EvolutionSimNode::get_soil_section() const {
    godot::Dictionary out;
    if (!current_frame_.current) {
        return out;
    }
    const auto& soil = current_frame_.current->world.soil;
    if (soil.nitrogen.empty()) {
        return out;
    }
    godot::PackedFloat32Array nitrogen;
    godot::PackedFloat32Array water;
    nitrogen.resize(static_cast<std::int64_t>(soil.nitrogen.size()));
    water.resize(static_cast<std::int64_t>(soil.water.size()));
    std::copy(soil.nitrogen.begin(), soil.nitrogen.end(), nitrogen.ptrw());
    std::copy(soil.water.begin(), soil.water.end(), water.ptrw());
    out["tick"] = static_cast<std::int64_t>(current_frame_.current->header.tick);
    out["width"] = soil.width;
    out["depth"] = soil.depth;
    out["voxel_size"] = soil.voxel_size;
    out["max_nitrogen"] = soil.max_nitrogen;
    out["max_water"] = soil.max_water;
    out["nitrogen"] = nitrogen;
    out["water"] = water;
    return out;
}

namespace {
/// Two [0, 1] fields interleaved as RG8 texels, ready for Image::FORMAT_RG8.
godot::PackedByteArray to_rg8(const std::vector<float>& r, const std::vector<float>& g) {
    godot::PackedByteArray out;
    const std::size_t n = std::min(r.size(), g.size());
    out.resize(static_cast<std::int64_t>(n * 2));
    std::uint8_t* bytes = out.ptrw();
    for (std::size_t i = 0; i < n; ++i) {
        bytes[i * 2] = static_cast<std::uint8_t>(std::clamp(r[i], 0.0F, 1.0F) * 255.0F + 0.5F);
        bytes[i * 2 + 1] = static_cast<std::uint8_t>(std::clamp(g[i], 0.0F, 1.0F) * 255.0F + 0.5F);
    }
    return out;
}
}  // namespace

/// Empty until a snapshot carries scent (EVOL_SCENT); the viewer keeps the last one it saw.
godot::Dictionary EvolutionSimNode::get_scent_overlay() const {
    godot::Dictionary out;
    if (!current_frame_.current) {
        return out;
    }
    const auto& world = current_frame_.current->world;
    const auto& scent = world.scent;
    if (scent.plant_trail.empty() && scent.air_plant.empty() && world.carcasses.empty()) {
        return out;
    }
    out["tick"] = static_cast<std::int64_t>(current_frame_.current->header.tick);
    out["width"] = scent.width;
    out["depth"] = scent.depth;
    out["cell_size"] = scent.cell_size;
    out["trail_rg8"] = to_rg8(scent.plant_trail, scent.meat_trail);  // plant odour R, meat odour G
    out["air_width"] = scent.air_width;
    out["air_depth"] = scent.air_depth;
    out["air_cell_size"] = scent.air_cell_size;
    out["air_rg8"] = to_rg8(scent.air_plant, scent.air_meat);
    out["wind"] = godot::Vector2(scent.wind_x, scent.wind_z);
    godot::PackedVector3Array positions;
    godot::PackedFloat32Array energy;
    positions.resize(static_cast<std::int64_t>(world.carcasses.size()));
    energy.resize(static_cast<std::int64_t>(world.carcasses.size()));
    for (std::size_t i = 0; i < world.carcasses.size(); ++i) {
        const auto& c = world.carcasses[i];
        positions.set(static_cast<std::int64_t>(i), godot::Vector3(static_cast<float>(c.position.x),
                                                                   static_cast<float>(c.position.y),
                                                                   static_cast<float>(c.position.z)));
        energy.set(static_cast<std::int64_t>(i), c.energy);
    }
    out["carcass_positions"] = positions;
    out["carcass_energy"] = energy;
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
        out["solar_phase"] = hud.solar_phase;
        out["daylight"] = hud.daylight;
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
    out["solar_phase"] = hud.solar_phase;
    out["daylight"] = hud.daylight;
    return out;
}

namespace {

[[nodiscard]] godot::Dictionary entity_to_dict(const sim_api::EntityInspection& inspection) {
    godot::Dictionary out;
    out["found"] = true;
    out["id"] = static_cast<std::int64_t>(inspection.id);
    out["kind"] = static_cast<int>(inspection.kind);
    out["position"] = to_godot(inspection.position);
    out["velocity"] = to_godot(inspection.velocity);
    out["energy"] = inspection.energy;
    out["max_energy"] = inspection.max_energy;
    out["health"] = inspection.health;
    out["max_health"] = inspection.max_health;
    out["age"] = inspection.age;
    out["genome_id"] = static_cast<std::int64_t>(inspection.genome_id);
    out["species_id"] = static_cast<std::int32_t>(inspection.species_id);
    out["lineage_id"] = static_cast<std::int64_t>(inspection.lineage_id);
    out["diet"] = static_cast<int>(inspection.diet);
    out["name"] = godot::String(inspection.name.c_str());
    return out;
}

[[nodiscard]] godot::Dictionary brain_to_dict(const sim_api::BrainInspection& brain) {
    godot::Array ports;
    for (const auto& port : brain.ports) {
        godot::Dictionary entry;
        entry["index"] = port.index;
        entry["name"] = godot::String(port.name.c_str());
        entry["side"] = port.side;
        entry["antisymmetric"] = port.antisymmetric;
        ports.push_back(entry);
    }
    godot::Array nodes;
    for (const auto& node : brain.nodes) {
        godot::Dictionary entry;
        entry["id"] = node.id;
        entry["role"] = node.role == sim_api::BrainNodeRole::Hidden ? "hidden" : "output";
        entry["name"] = godot::String(node.name.c_str());
        entry["side"] = node.side;
        entry["activation"] = node.activation;
        entry["bias"] = node.bias;
        entry["tau_s"] = node.tau_s;
        nodes.push_back(entry);
    }
    godot::Array edges;
    for (const auto& edge : brain.edges) {
        godot::Dictionary entry;
        entry["source"] = edge.source;
        entry["target"] = edge.target;
        entry["channel"] = edge.channel;
        entry["base_weight"] = edge.base_weight;
        entry["effective_weight"] = edge.effective_weight;
        edges.push_back(entry);
    }
    godot::Array channels;
    for (const auto& channel : brain.channels) {
        godot::Dictionary entry;
        entry["index"] = channel.index;
        entry["antisymmetric"] = channel.antisymmetric;
        entry["gain"] = channel.gain;
        entry["base"] = channel.base;
        entry["plastic_offset"] = channel.plastic_offset;
        entry["eligibility"] = channel.eligibility;
        entry["plastic"] = channel.plastic;
        entry["edge_count"] = static_cast<std::int64_t>(channel.edge_count);
        channels.push_back(entry);
    }
    godot::PackedFloat32Array drives;  // hunger, thirst, valence, pain
    for (const float modulator : brain.modulators) {
        drives.push_back(modulator);
    }

    godot::Dictionary out;
    out["found"] = true;
    out["id"] = static_cast<std::int64_t>(brain.id);
    out["brain_kind"] = "affinity";
    out["synapse_count"] = static_cast<std::int64_t>(brain.physical_synapses);
    out["metabolic_cost"] = brain.metabolic_cost;
    out["ports"] = ports;
    out["nodes"] = nodes;
    out["edges"] = edges;
    out["channels"] = channels;
    out["drives"] = drives;
    return out;
}

}  // namespace

// In the product runtime both inspections are asynchronous: the call selects the entity and
// returns what the sim thread cached for it, "pending" until its next refresh (~one tick).
godot::Dictionary EvolutionSimNode::inspect_entity(std::int64_t stable_id) const {
    const auto id = static_cast<sim::EntityStableId>(stable_id);
    std::optional<sim_api::EntityInspection> inspection;
    if (runtime_) {
        runtime_->set_inspected_entity(id);
        if (runtime_->latest_inspected_entity() != id) {
            godot::Dictionary pending;
            pending["pending"] = true;
            pending["stable_id"] = stable_id;
            return pending;
        }
        inspection = runtime_->latest_entity_inspection();
    } else {
        inspection = sim().inspect_entity(id);
    }
    if (!inspection.has_value() || inspection->id != id) {
        godot::Dictionary out;
        out["found"] = false;
        return out;
    }
    return entity_to_dict(*inspection);
}

godot::Dictionary EvolutionSimNode::inspect_brain(std::int64_t stable_id) const {
    const auto id = static_cast<sim::EntityStableId>(stable_id);
    std::optional<sim_api::BrainInspection> brain;
    if (runtime_) {
        runtime_->set_inspected_entity(id);
        if (runtime_->latest_inspected_entity() != id) {
            godot::Dictionary pending;
            pending["found"] = false;
            pending["pending"] = true;
            return pending;
        }
        brain = runtime_->latest_brain_inspection();
    } else {
        brain = sim().inspect_brain(id);
    }
    if (!brain.has_value() || brain->id != id) {
        godot::Dictionary out;
        out["found"] = false;
        return out;
    }
    return brain_to_dict(*brain);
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
        const auto sequence = runtime_->submit_command(product_command);
        godot::Dictionary out;
        // Queued for the runner thread; the per-command result is not reported back yet.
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
