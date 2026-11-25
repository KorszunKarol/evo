#include "evolution/sim_api/simulation_runner.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace evolution::sim_api {

namespace {

void normalize_policy(ProductTimePolicy& policy) {
    if (!std::isfinite(policy.target_sim_ticks_per_second) || policy.target_sim_ticks_per_second <= 0.0) {
        policy.target_sim_ticks_per_second = 60.0;
    }
    if (policy.snapshot_every_n_ticks == 0) {
        policy.snapshot_every_n_ticks = 1;
    }
    if (policy.max_catchup_ticks_per_loop == 0) {
        policy.max_catchup_ticks_per_loop = 1;
    }
}

void mix(std::uint64_t& hash, std::uint64_t value) noexcept {
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    for (int i = 0; i < 8; ++i) {
        hash ^= (value >> (i * 8)) & 0xFFU;
        hash *= kPrime;
    }
}

void mix_float(std::uint64_t& hash, double value, double scale = 100'000.0) noexcept {
    if (!std::isfinite(value)) {
        mix(hash, std::numeric_limits<std::uint64_t>::max());
        return;
    }
    mix(hash, static_cast<std::uint64_t>(static_cast<std::int64_t>(std::llround(value * scale))));
}

void append_dirty_index(std::vector<DirtyRange>& ranges, std::uint32_t index) {
    if (!ranges.empty() && ranges.back().end == index) {
        ranges.back().end = index + 1;
        return;
    }
    ranges.push_back(DirtyRange{index, index + 1});
}

}  // namespace

SimulationRunner::SimulationRunner(CommandQueue& commands, SnapshotRingBuffer& snapshots)
    : commands_(commands), snapshots_(snapshots) {
}

SimulationRunner::~SimulationRunner() {
    stop();
}

CommandResult SimulationRunner::start(const SimConfig& config, ProductTimePolicy policy) {
    if (running_.load(std::memory_order_acquire)) {
        return CommandResult{.code = ResultCode::Rejected, .message = "product runtime already running"};
    }

    normalize_policy(policy);
    policy_ = policy;  // Written before the thread starts; immutable while running.

    paused_.store(policy.start_paused, std::memory_order_release);
    requested_steps_.store(0, std::memory_order_release);
    tick_count_.store(0, std::memory_order_release);
    skipped_snapshots_.store(0, std::memory_order_release);
    submitted_commands_.store(0, std::memory_order_release);
    sim_time_s_.store(0.0, std::memory_order_release);
    next_snapshot_seq_ = 1;

    running_.store(true, std::memory_order_release);
    thread_ = std::jthread([this, config] { thread_main(config); });
    return {};
}

void SimulationRunner::stop() {
    const bool was_running = running_.exchange(false, std::memory_order_acq_rel);
    if (was_running && thread_.joinable()) {
        thread_.request_stop();
        thread_.join();
    }
}

void SimulationRunner::set_paused(bool paused) noexcept {
    paused_.store(paused, std::memory_order_release);
}

void SimulationRunner::request_step() noexcept {
    requested_steps_.fetch_add(1, std::memory_order_acq_rel);
}

void SimulationRunner::set_inspected_entity(StableId id) noexcept {
    if (inspected_entity_id_.exchange(id, std::memory_order_acq_rel) != id) {
        inspection_dirty_.store(true, std::memory_order_release);
    }
}

StableId SimulationRunner::latest_inspected_entity() const {
    const std::lock_guard lock(inspection_mutex_);
    return cached_inspected_id_;
}

std::optional<EntityInspection> SimulationRunner::latest_entity_inspection() const {
    const std::lock_guard lock(inspection_mutex_);
    return cached_entity_inspection_;
}

std::optional<BrainInspection> SimulationRunner::latest_brain_inspection() const {
    const std::lock_guard lock(inspection_mutex_);
    return cached_brain_inspection_;
}

void SimulationRunner::refresh_inspection() {
    inspection_dirty_.store(false, std::memory_order_release);
    const StableId id = inspected_entity_id_.load(std::memory_order_acquire);
    std::optional<EntityInspection> entity;
    std::optional<BrainInspection> brain;
    if (id != 0 && sim_) {
        entity = sim_->inspect_entity(id);
        brain = sim_->inspect_brain(id);
        inspected_tick_ = sim_->tick_count();
    }
    const std::lock_guard lock(inspection_mutex_);
    cached_inspected_id_ = id;
    cached_entity_inspection_ = std::move(entity);
    cached_brain_inspection_ = std::move(brain);
}

RuntimeStats SimulationRunner::stats() const {
    RuntimeStats out{};
    out.running = running_.load(std::memory_order_acquire);
    out.paused = paused_.load(std::memory_order_acquire);
    out.tick_count = tick_count_.load(std::memory_order_acquire);
    out.published_snapshots = snapshots_.published_sequence();
    out.skipped_snapshots = skipped_snapshots_.load(std::memory_order_acquire);
    out.submitted_commands = submitted_commands_.load(std::memory_order_acquire);
    out.sim_time_s = sim_time_s_.load(std::memory_order_acquire);
    return out;
}

void SimulationRunner::thread_main(SimConfig config) {
    pending_commands_.clear();
    config.fixed_dt = policy_.fixed_dt_s;
    sim_ = std::make_unique<EvolutionSim>(config);
    maybe_publish_snapshot(true);

    auto next_tick_time = std::chrono::steady_clock::now();
    while (running_.load(std::memory_order_acquire)) {
        // A new selection is answered between ticks, also while paused.
        if (inspection_dirty_.load(std::memory_order_acquire)) {
            refresh_inspection();
        }
        const ProductTimePolicy& policy = policy_;
        const bool step_requested = requested_steps_.load(std::memory_order_acquire) > 0;
        if (paused_.load(std::memory_order_acquire) && !step_requested) {
            maybe_publish_snapshot();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        if (step_requested) {
            requested_steps_.fetch_sub(1, std::memory_order_acq_rel);
            run_one_tick();
            maybe_publish_snapshot(true);
            continue;
        }

        if (!policy.sleep_to_realtime) {
            run_one_tick();
            maybe_publish_snapshot();
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now < next_tick_time) {
            std::this_thread::sleep_until(next_tick_time);
            continue;
        }

        std::uint32_t ticks_run = 0;
        while (running_.load(std::memory_order_acquire) && ticks_run < policy.max_catchup_ticks_per_loop &&
               std::chrono::steady_clock::now() >= next_tick_time) {
            run_one_tick();
            maybe_publish_snapshot();
            next_tick_time += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double>(1.0 / policy.target_sim_ticks_per_second));
            ++ticks_run;
        }
    }

    sim_.reset();
    pending_commands_.clear();
}

void SimulationRunner::run_one_tick() {
    const std::uint64_t tick = tick_count_.load(std::memory_order_relaxed) + 1;
    drain_commands_for_tick(tick);
    sim_->tick();
    tick_count_.store(sim_->tick_count(), std::memory_order_release);
    sim_time_s_.store(sim_->time(), std::memory_order_release);
}

void SimulationRunner::drain_commands_for_tick(std::uint64_t tick) {
    commands_.drain_into(pending_commands_);

    for (auto& command : pending_commands_) {
        if (command.target_tick == 0) {
            command.target_tick = tick;
        }
    }
    std::stable_sort(pending_commands_.begin(), pending_commands_.end(), [](const ProductCommand& a, const ProductCommand& b) {
        if (a.target_tick != b.target_tick) {
            return a.target_tick < b.target_tick;
        }
        return a.sequence < b.sequence;
    });

    const auto first_future = std::find_if(
        pending_commands_.begin(), pending_commands_.end(),
        [tick](const ProductCommand& command) { return command.target_tick > tick; });
    for (auto command = pending_commands_.begin(); command != first_future; ++command) {
        (void)sim_->submit_command(command->sim_command);
        submitted_commands_.fetch_add(1, std::memory_order_acq_rel);
    }
    pending_commands_.erase(pending_commands_.begin(), first_future);
}

void SimulationRunner::maybe_publish_snapshot(bool force) {
    const ProductTimePolicy& policy = policy_;
    if (!policy.publish_snapshots || !sim_) {
        return;
    }

    const auto tick = sim_->tick_count();
    if (!force && policy.snapshot_every_n_ticks > 1 && (tick % policy.snapshot_every_n_ticks) != 0) {
        return;
    }

    // Refreshed even when the ring is full and the frame is skipped. Paused, the loop republishes
    // the same tick every millisecond and the inspection can't change, so it waits for a new tick.
    if (inspected_entity_id_.load(std::memory_order_acquire) != 0 && tick != inspected_tick_) {
        refresh_inspection();
    }

    auto slot = snapshots_.acquire_write_slot();
    if (!slot) {
        skipped_snapshots_.fetch_add(1, std::memory_order_acq_rel);
        return;
    }

    SnapshotConfig config{};
    config.include_terrain = force || tick == 0;
    config.include_water = force || tick == 0;
    config.include_biomes = force || tick == 0;
    // Soil changes on second timescales; the viewer keeps the last section it saw.
    constexpr std::uint64_t kSoilSnapshotEveryTicks = 30;
    config.include_soil = force || (tick % kSoilSnapshotEveryTicks) == 0;
    config.include_scent = config.include_soil;
    slot->world = sim_->build_world_snapshot(config);
    slot->header.snapshot_seq = next_snapshot_seq_++;
    slot->header.tick = slot->world.tick_count;
    slot->header.sim_time_s = slot->world.sim_time;
    slot->header.fixed_dt_s = policy.fixed_dt_s;
    populate_snapshot_diff(*slot, force);
    snapshots_.publish(std::move(slot));
}

void SimulationRunner::populate_snapshot_diff(RenderSnapshot& snapshot, bool force) {
    std::unordered_map<StableId, std::uint64_t> current_creatures;
    std::unordered_map<StableId, std::uint64_t> current_plants;
    current_creatures.reserve(snapshot.world.creatures.size());
    current_plants.reserve(snapshot.world.plants.size());

    snapshot.diff.clear_keep_capacity();
    snapshot.diff.full_refresh = force || (last_creature_state_.empty() && last_plant_state_.empty());

    for (std::size_t i = 0; i < snapshot.world.creatures.size(); ++i) {
        const auto& creature = snapshot.world.creatures[i];
        const StableId id = creature.id;
        const std::uint64_t state_hash = hash_creature_render_state(creature);
        current_creatures.emplace(id, state_hash);
        if (snapshot.diff.full_refresh) {
            continue;
        }
        const auto previous = last_creature_state_.find(id);
        if (previous == last_creature_state_.end()) {
            snapshot.diff.spawned_creatures.push_back(id);
            append_dirty_index(snapshot.diff.dirty_creature_ranges, static_cast<std::uint32_t>(i));
        } else if (previous->second != state_hash) {
            append_dirty_index(snapshot.diff.dirty_creature_ranges, static_cast<std::uint32_t>(i));
        }
    }
    for (std::size_t i = 0; i < snapshot.world.plants.size(); ++i) {
        const auto& plant = snapshot.world.plants[i];
        const StableId id = plant.id;
        const std::uint64_t state_hash = hash_plant_render_state(plant);
        current_plants.emplace(id, state_hash);
        if (snapshot.diff.full_refresh) {
            continue;
        }
        const auto previous = last_plant_state_.find(id);
        if (previous == last_plant_state_.end()) {
            snapshot.diff.spawned_plants.push_back(id);
            append_dirty_index(snapshot.diff.dirty_plant_ranges, static_cast<std::uint32_t>(i));
        } else if (previous->second != state_hash) {
            append_dirty_index(snapshot.diff.dirty_plant_ranges, static_cast<std::uint32_t>(i));
        }
    }

    if (!snapshot.diff.full_refresh) {
        for (const auto& [id, _] : last_creature_state_) {
            if (!current_creatures.contains(id)) {
                snapshot.diff.removed_creatures.push_back(id);
            }
        }
        for (const auto& [id, _] : last_plant_state_) {
            if (!current_plants.contains(id)) {
                snapshot.diff.removed_plants.push_back(id);
            }
        }
    } else {
        if (!snapshot.world.creatures.empty()) {
            snapshot.diff.dirty_creature_ranges.push_back(
                DirtyRange{0, static_cast<std::uint32_t>(snapshot.world.creatures.size())});
        }
        if (!snapshot.world.plants.empty()) {
            snapshot.diff.dirty_plant_ranges.push_back(
                DirtyRange{0, static_cast<std::uint32_t>(snapshot.world.plants.size())});
        }
    }

    std::sort(snapshot.diff.spawned_creatures.begin(), snapshot.diff.spawned_creatures.end());
    std::sort(snapshot.diff.removed_creatures.begin(), snapshot.diff.removed_creatures.end());
    std::sort(snapshot.diff.spawned_plants.begin(), snapshot.diff.spawned_plants.end());
    std::sort(snapshot.diff.removed_plants.begin(), snapshot.diff.removed_plants.end());

    last_creature_state_ = std::move(current_creatures);
    last_plant_state_ = std::move(current_plants);
}

std::uint64_t SimulationRunner::hash_creature_render_state(const CreatureRenderInstance& creature) const noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    mix_float(hash, creature.position.x);
    mix_float(hash, creature.position.y);
    mix_float(hash, creature.position.z);
    mix_float(hash, creature.heading.x);
    mix_float(hash, creature.heading.z);
    mix_float(hash, creature.energy_fraction);
    mix_float(hash, creature.health_fraction);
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
    for (const auto& segment : creature.visual_traits.segments) {
        mix_float(hash, segment.length);
        mix_float(hash, segment.girth);
        mix_float(hash, segment.leg_length);
        mix_float(hash, segment.leg_thickness);
        mix(hash, segment.legs);
    }
    return hash;
}

std::uint64_t SimulationRunner::hash_plant_render_state(const PlantRenderInstance& plant) const noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    mix_float(hash, plant.position.x);
    mix_float(hash, plant.position.y);
    mix_float(hash, plant.position.z);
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
    return hash;
}

}  // namespace evolution::sim_api
