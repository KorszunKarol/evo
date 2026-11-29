#include "evolution/sim_api/evolution_sim.h"
#include "evolution/sim/components/biomechanics_v2.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/locomotion.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim_api/product_runtime.h"
#include "evolution/sim_api/snapshot_hash.h"
#include "evolution/sim_api/snapshot_ring_buffer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <unordered_set>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/genetics/body_plan.h"

namespace evolution::sim_api {
namespace {

[[nodiscard]] bool wait_for_frame(ProductRuntime& runtime,
                                  RenderFrameView& frame,
                                  std::uint64_t min_tick = 0,
                                  int attempts = 200) {
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (runtime.acquire_render_frame(frame) && frame.current != nullptr &&
            frame.current->header.tick >= min_tick) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

[[nodiscard]] std::vector<std::uint64_t> run_replay_hashes(const std::vector<ProductCommand>& commands,
                                                           std::uint32_t tick_count) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.telemetry_enabled = false;

    ProductTimePolicy policy{};
    policy.start_paused = true;
    policy.snapshot_every_n_ticks = 1;

    ProductRuntime runtime;
    EXPECT_TRUE(runtime.start(config, policy).ok());

    RenderFrameView frame;
    EXPECT_TRUE(wait_for_frame(runtime, frame, 0));

    std::size_t next_command = 0;
    std::vector<std::uint64_t> hashes;
    hashes.reserve(tick_count);

    for (std::uint32_t tick = 1; tick <= tick_count; ++tick) {
        while (next_command < commands.size() &&
               commands[next_command].target_tick == tick) {
            EXPECT_NE(runtime.submit_command(commands[next_command]), 0U);
            ++next_command;
        }
        runtime.step_one_tick();
        EXPECT_TRUE(wait_for_frame(runtime, frame, tick));
        hashes.push_back(hash_render_snapshot(*frame.current, SnapshotHashOptions{.include_diff = false}));
    }

    runtime.stop();
    EXPECT_EQ(next_command, commands.size());
    return hashes;
}

}  // namespace

TEST(SimApi, InitialEntitiesHaveStableIdsBeforeFirstTick) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    EvolutionSim sim(config);
    const WorldSnapshot snapshot = sim.build_world_snapshot(SnapshotConfig{
        .include_terrain = false,
        .include_water = false,
        .include_biomes = false,
    });

    ASSERT_FALSE(snapshot.flora_v3_plants.empty());
    ASSERT_FALSE(snapshot.creatures.empty());
    std::unordered_set<sim::EntityStableId> ids;
    for (const auto& plant : snapshot.flora_v3_plants) {
        EXPECT_NE(plant.id, 0U);
        EXPECT_TRUE(ids.insert(plant.id).second);
    }
    for (const auto& creature : snapshot.creatures) {
        EXPECT_NE(creature.id, 0U);
        EXPECT_TRUE(ids.insert(creature.id).second);
    }
}

TEST(SimApi, VisualTraitsMatchHeritableGenomeFields) {
    SimConfig config{};
    config.scenario_name = "product_viewer";
    config.serial_jobs = true;
    EvolutionSim sim(config);
    const auto snapshot = sim.build_world_snapshot();

    sim::SimulationConfig runtime{};
    runtime.jobs.serial_mode = true;
    sim::SimulationApp reference(runtime);
    genetics::GenomeStorage genomes;
    const auto resolved = sim::resolve_scenario(sim::ScenarioRequest{.scenario_name = "product_viewer"});
    sim::setup_scenario(reference, genomes, resolved.scenario);
    ASSERT_FALSE(snapshot.creatures.empty());
    for (const auto& creature : snapshot.creatures) {
        const auto* genome = genomes.get(creature.genome_id);
        ASSERT_NE(genome, nullptr);
        const auto* body = genome->body();
        ASSERT_NE(body, nullptr);
        const auto& traits = creature.visual_traits;
        EXPECT_EQ(traits.body_family, static_cast<std::uint8_t>(body->shape()));
        EXPECT_EQ(traits.generation, genome->generation());
        EXPECT_FLOAT_EQ(traits.genome_color_r, body->color()->x());
        EXPECT_FLOAT_EQ(traits.genome_color_g, body->color()->y());
        EXPECT_FLOAT_EQ(traits.genome_color_b, body->color()->z());
        EXPECT_FLOAT_EQ(traits.density, (genome->cached()->trait_latent()->Get(2) + 1.0F) * 0.5F);
        EXPECT_FLOAT_EQ(traits.brain_complexity, genome->cached()->trait_latent()->Get(6));
        const auto plan = genetics::PlanGenes(*body);
        EXPECT_EQ(traits.segment_count, plan.segment_count);
        // Summary dimensions are the BiomechanicsV2 expressed body (MorphologyComponent), and
        // per-segment dimensions carry the BiomechanicsV2 unit-soma metres when expressed.
        const sim::MorphologyComponent* morphology = nullptr;
        const sim::BiomechanicsV2* v2_body = nullptr;
        for (const auto [entity, stable, shape] :
             reference.registry().view<const sim::EntityStableIdComponent, const sim::MorphologyComponent>().each()) {
            if (stable.id == creature.id) {
                morphology = &shape;
                v2_body = reference.registry().try_get<sim::BiomechanicsV2>(entity);
            }
        }
        ASSERT_NE(morphology, nullptr);
        EXPECT_EQ(traits.leg_pairs, morphology->leg_pairs);
        EXPECT_FLOAT_EQ(traits.body_length, static_cast<float>(morphology->length));
        EXPECT_FLOAT_EQ(traits.body_height, static_cast<float>(morphology->height));
        EXPECT_FLOAT_EQ(traits.armour, plan.armour);
        if (v2_body != nullptr && v2_body->has_plan) {
            const auto split = sim::biomechanics_v2::unit_soma(v2_body->budget, v2_body->plan, v2_body->food_g);
            EXPECT_FLOAT_EQ(traits.soma_scale, static_cast<float>(split.soma_scale));
            EXPECT_FLOAT_EQ(traits.brood_wide, static_cast<float>(split.brood_wide));
            EXPECT_FLOAT_EQ(traits.shell_sleeve, static_cast<float>(split.shell_sleeve));
            for (std::size_t i = 0; i < split.unit.segment_count; ++i) {
                EXPECT_FLOAT_EQ(traits.segments[i].leg_length, static_cast<float>(split.unit.segments[i].leg_length_m));
                EXPECT_EQ(traits.segments[i].legs != 0, split.unit.segments[i].legs);
            }
        } else {
            for (std::size_t i = 0; i < plan.segment_count; ++i) {
                EXPECT_FLOAT_EQ(traits.segments[i].leg_length, plan.segments[i].leg_length);
                EXPECT_EQ(traits.segments[i].legs != 0, plan.segments[i].legs);
            }
        }
        EXPECT_EQ(traits.pattern_seed,
                  static_cast<std::uint32_t>(traits.genome_color_r * 31.0F) * 1024U +
                  static_cast<std::uint32_t>(traits.genome_color_g * 31.0F) * 32U +
                  static_cast<std::uint32_t>(traits.genome_color_b * 31.0F));
    }
}

TEST(ProductRuntime, SnapshotHashCapturesGenomeVisualFields) {
    RenderSnapshot original{};
    original.world.creatures.emplace_back();
    const auto hash = hash_render_snapshot(original);
    for (auto field : {&CreatureVisualTraits::genome_color_r, &CreatureVisualTraits::genome_color_g,
                       &CreatureVisualTraits::genome_color_b, &CreatureVisualTraits::density,
                       &CreatureVisualTraits::brain_complexity}) {
        auto changed = original;
        changed.world.creatures.front().visual_traits.*field += 0.1F;
        EXPECT_NE(hash, hash_render_snapshot(changed));
    }
    auto changed = original;
    changed.world.creatures.front().visual_traits.generation = 1;
    EXPECT_NE(hash, hash_render_snapshot(changed));
    auto reshaped = original;
    reshaped.world.creatures.front().visual_traits.segments[3].leg_length = 0.4F;
    EXPECT_NE(hash, hash_render_snapshot(reshaped));
}

TEST(ProductRuntime, SnapshotHashCapturesDiseaseFields) {
    RenderSnapshot original{};
    original.world.creatures.emplace_back();
    const auto hash = hash_render_snapshot(original);
    for (auto field : {&CreatureRenderInstance::infection_load,
                       &CreatureRenderInstance::immune_investment}) {
        auto changed = original;
        changed.world.creatures.front().*field = 0.4F;
        EXPECT_NE(hash, hash_render_snapshot(changed));
    }
}

TEST(SimApi, BuildsProductSnapshotWithStableIds) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    EvolutionSim sim(config);
    sim.tick();

    const WorldSnapshot snapshot = sim.build_world_snapshot(SnapshotConfig{
        .max_plants = 128,
        .max_creatures = 128,
        .include_terrain = true,
        .include_water = true,
        .include_biomes = true,
    });

    EXPECT_EQ(snapshot.tick_count, 1u);
    EXPECT_GT(snapshot.terrain.width, 0);
    EXPECT_GT(snapshot.terrain.height, 0);
    ASSERT_FALSE(snapshot.flora_v3_plants.empty());
    ASSERT_FALSE(snapshot.creatures.empty());
    EXPECT_NE(snapshot.flora_v3_plants.front().id, 0u);
    EXPECT_NE(snapshot.creatures.front().id, 0u);

    const auto inspection = sim.inspect_entity(snapshot.creatures.front().id);
    ASSERT_TRUE(inspection.has_value());
    EXPECT_EQ(inspection->kind, EntityKind::Creature);
    EXPECT_EQ(inspection->id, snapshot.creatures.front().id);
}

TEST(SimApi, ScentOverlayIsFilledAndReadingItChangesNothing) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.telemetry_enabled = false;
    EvolutionSim observed(config);
    EvolutionSim unobserved(config);
    const SnapshotConfig overlay{.include_terrain = false, .include_water = false, .include_biomes = false,
                                 .include_scent = true};
    for (int step = 0; step < 12; ++step) {
        observed.tick_n(10);
        unobserved.tick_n(10);
        (void)observed.build_world_snapshot(overlay);
    }
    const WorldSnapshot a = observed.build_world_snapshot(overlay);
    const WorldSnapshot b = unobserved.build_world_snapshot(overlay);
    ASSERT_GT(a.scent.width, 0);
    ASSERT_EQ(a.scent.plant_trail.size(), static_cast<std::size_t>(a.scent.width) * a.scent.depth);
    ASSERT_EQ(a.scent.air_plant.size(), static_cast<std::size_t>(a.scent.air_width) * a.scent.air_depth);
    EXPECT_GT(*std::max_element(a.scent.plant_trail.begin(), a.scent.plant_trail.end()), 0.0F);
    EXPECT_EQ(a.scent.plant_trail, b.scent.plant_trail);
    EXPECT_EQ(a.scent.meat_trail, b.scent.meat_trail);
    EXPECT_EQ(a.scent.air_plant, b.scent.air_plant);
    EXPECT_EQ(a.scent.wind_x, b.scent.wind_x);
    ASSERT_EQ(a.creatures.size(), b.creatures.size());
    for (std::size_t i = 0; i < a.creatures.size(); ++i) {
        EXPECT_EQ(a.creatures[i].id, b.creatures[i].id);
        EXPECT_EQ(a.creatures[i].position.x, b.creatures[i].position.x);
        EXPECT_EQ(a.creatures[i].position.z, b.creatures[i].position.z);
        EXPECT_EQ(a.creatures[i].energy_fraction, b.creatures[i].energy_fraction);
    }
    // Scent off: the overlay stays empty.
    config.raw_overrides = {{"EVOL_SCENT", "0", "test"}};
    EvolutionSim plain(config);
    plain.tick_n(10);
    EXPECT_TRUE(plain.build_world_snapshot(overlay).scent.plant_trail.empty());
}

TEST(SimApi, SnapshotCarriesCarcassesAndObservedBehaviour) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.telemetry_enabled = false;
    EvolutionSim sim(config);
    const SnapshotConfig lean{.include_terrain = false, .include_water = false, .include_biomes = false};
    bool v2_bodies = false;
    bool turned = false;
    for (int step = 0; step < 30; ++step) {
        sim.tick_n(20);
        const WorldSnapshot snapshot = sim.build_world_snapshot(lean);
        for (const auto& creature : snapshot.creatures) {
            for (const float activity : {creature.bite_activity, creature.attack_activity, creature.courtship_activity}) {
                EXPECT_GE(activity, 0.0F);
                EXPECT_LE(activity, 1.0F);
            }
            EXPECT_LE(std::abs(creature.turn_rate), 3.5F);
            v2_bodies = v2_bodies || creature.visual_traits.limb_radius_m > 0.0F;
            turned = turned || creature.turn_rate != 0.0F;
        }
        for (std::size_t i = 0; i < snapshot.carcasses.size(); ++i) {
            const auto& carcass = snapshot.carcasses[i];
            if (i > 0) {
                EXPECT_LT(snapshot.carcasses[i - 1].id, carcass.id);
            }
            EXPECT_GE(carcass.grams, 0.0F);
            EXPECT_FLOAT_EQ(carcass.radius_m, static_cast<float>(0.06 * std::cbrt(carcass.grams * 0.001)));
            EXPECT_LE(carcass.born_tick, snapshot.tick_count);
        }
    }
    // BiomechanicsV2 bodies publish their yaw rate; wandering animals turn.
    EXPECT_EQ(turned, v2_bodies);
}

TEST(SimApi, HudDaylightMatchesPlantLightClock) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    EvolutionSim sim(config);
    for (int i = 0; i < 5; ++i) {
        sim.tick();
    }
    const WorldSnapshot snapshot = sim.build_world_snapshot(SnapshotConfig{});
    // Default scenario light clock: 600 s day, 0.15 minimum light.
    const sim::PrimaryProductionConfig production{};
    EXPECT_DOUBLE_EQ(snapshot.hud.daylight, sim::solar_daylight(production, snapshot.sim_time));
    EXPECT_DOUBLE_EQ(snapshot.hud.solar_phase, sim::solar_day_fraction(production, snapshot.sim_time));
    EXPECT_GE(snapshot.hud.solar_phase, 0.0);
    EXPECT_LT(snapshot.hud.solar_phase, 1.0);

    // Noon is full light, midnight is the floor, and phase wraps per day.
    EXPECT_DOUBLE_EQ(sim::solar_daylight(production, 0.0), 1.0);
    EXPECT_NEAR(sim::solar_daylight(production, 300.0), 0.15, 1e-12);
    EXPECT_NEAR(sim::solar_day_fraction(production, 750.0), 0.25, 1e-12);
    sim::PrimaryProductionConfig disabled{};
    disabled.solar_day_length_s = 0.0;
    EXPECT_DOUBLE_EQ(sim::solar_daylight(disabled, 123.0), 1.0);
    EXPECT_DOUBLE_EQ(sim::solar_day_fraction(disabled, 123.0), 0.0);
}

TEST(SimApi, InspectBrainExposesAffinityGraphAndLiveState) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.telemetry_enabled = false;
    config.overrides.initial_population = 12U;
    config.raw_overrides = {{"EVOL_INITIAL_BRAIN_KIND", "affinity", "test"}};
    EvolutionSim sim(config);
    sim.tick_n(120);

    const auto snapshot = sim.build_world_snapshot(SnapshotConfig{
        .include_terrain = false,
        .include_water = false,
        .include_biomes = false,
    });
    ASSERT_FALSE(snapshot.creatures.empty());
    const auto brain = sim.inspect_brain(snapshot.creatures.front().id);
    ASSERT_TRUE(brain.has_value());
    EXPECT_EQ(brain->id, snapshot.creatures.front().id);
    ASSERT_EQ(brain->ports.size(), 45U);
    EXPECT_EQ(brain->ports[35].name, "scent_a_sig1_l");
    EXPECT_EQ(brain->ports[35].side, -1);
    EXPECT_TRUE(brain->ports[40].antisymmetric);
    EXPECT_EQ(brain->ports[41].name, "prey_in_reach");
    EXPECT_EQ(brain->ports[41].side, 0);
    EXPECT_EQ(brain->ports[42].name, "water_depth_l");
    EXPECT_EQ(brain->ports[42].side, -1);
    EXPECT_EQ(brain->ports[43].name, "water_depth_r");
    EXPECT_EQ(brain->ports[43].side, +1);
    EXPECT_EQ(brain->ports[44].name, "immersion");
    EXPECT_EQ(brain->ports[44].side, 0);
    std::size_t hidden = 0;
    std::size_t outputs = 0;
    for (const auto& node : brain->nodes) {
        (node.role == BrainNodeRole::Hidden ? hidden : outputs) += 1;
    }
    EXPECT_EQ(hidden, 12U);
    EXPECT_EQ(outputs, 8U);
    EXPECT_EQ(brain->nodes[12].name, "thrust");
    ASSERT_FALSE(brain->edges.empty());
    ASSERT_EQ(brain->channels.size(), 8U);
    bool active = false;
    for (const auto& node : brain->nodes) active |= node.activation != 0.0f;
    EXPECT_TRUE(active) << "120 ticks left every neuron at rest";
    for (const auto& edge : brain->edges) {
        EXPECT_LT(edge.source, 45U + 12U);
        EXPECT_GE(edge.target, 45U);
        EXPECT_FLOAT_EQ(edge.effective_weight, edge.base_weight * brain->channels[edge.channel].gain);
    }
    EXPECT_EQ(brain->physical_synapses, brain->edges.size());

    config.raw_overrides = {{"EVOL_INITIAL_BRAIN_KIND", "neat", "test"}};
    EvolutionSim fallback(config);
    const auto fallback_snapshot = fallback.build_world_snapshot();
    ASSERT_FALSE(fallback_snapshot.creatures.empty());
    EXPECT_TRUE(fallback.inspect_brain(fallback_snapshot.creatures.front().id).has_value());
}

TEST(SimApi, QueuesCommandsAtTickBoundary) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.raw_overrides = {{"EVOL_FLORA_V3", "0", "test"}};

    EvolutionSim sim(config);
    const WorldSnapshot before = sim.build_world_snapshot(SnapshotConfig{
        .include_terrain = false,
        .include_water = false,
        .include_biomes = false,
    });
    ASSERT_FALSE(before.creatures.empty());
    const auto target_id = before.creatures.front().id;

    SimCommand add{};
    add.type = SimCommandType::AddEnergy;
    add.target = target_id;
    add.amount = 1.0;
    EXPECT_TRUE(sim.submit_command(add).ok());

    SimCommand kill{};
    kill.type = SimCommandType::KillEntity;
    kill.target = target_id;
    EXPECT_TRUE(sim.submit_command(kill).ok());

    sim.tick();

    const WorldSnapshot after = sim.build_world_snapshot(SnapshotConfig{
        .include_terrain = false,
        .include_water = false,
        .include_biomes = false,
    });
    EXPECT_LT(after.creatures.size(), before.creatures.size());
    const auto still_alive = std::find_if(after.creatures.begin(), after.creatures.end(),
                                          [&](const auto& c) { return c.id == target_id; });
    EXPECT_EQ(still_alive, after.creatures.end());
}

TEST(SimApi, ResolvesSharedRegistryScenarioNames) {
    SimConfig config{};
    config.scenario_name = "water_food_tradeoff";
    config.serial_jobs = true;
    config.overrides.initial_population = 8U;
    config.overrides.initial_plants = 32U;

    EvolutionSim sim(config);
    sim.tick();

    const WorldSnapshot snapshot = sim.build_world_snapshot(SnapshotConfig{
        .max_plants = 64,
        .max_creatures = 16,
        .include_terrain = false,
        .include_water = false,
        .include_biomes = false,
    });
    EXPECT_EQ(snapshot.tick_count, 1U);
    EXPECT_FALSE(snapshot.creatures.empty());
}

TEST(ProductRuntime, PublishesSnapshotsWhileTickingAsynchronously) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    ProductTimePolicy policy{};
    policy.target_sim_ticks_per_second = 120.0;
    policy.max_catchup_ticks_per_loop = 2;
    policy.snapshot_every_n_ticks = 1;

    ProductRuntime runtime;
    ASSERT_TRUE(runtime.start(config, policy).ok());

    RenderFrameView frame;
    for (int attempt = 0; attempt < 100 && !runtime.acquire_render_frame(frame); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(frame);

    std::uint64_t observed_tick = 0;
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (runtime.acquire_render_frame(frame)) {
            observed_tick = frame.current->header.tick;
            if (observed_tick > 0) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    runtime.stop();
    EXPECT_GT(observed_tick, 0U);
    EXPECT_GE(runtime.stats().published_snapshots, 1U);
}

TEST(ProductRuntime, TimeScaleIsClampedAndIgnoresNonFinite) {
    ProductRuntime runtime;
    EXPECT_DOUBLE_EQ(runtime.time_scale(), 1.0);
    runtime.set_time_scale(4.0);
    EXPECT_DOUBLE_EQ(runtime.time_scale(), 4.0);
    runtime.set_time_scale(100.0);
    EXPECT_DOUBLE_EQ(runtime.time_scale(), 8.0);
    runtime.set_time_scale(0.0);
    EXPECT_DOUBLE_EQ(runtime.time_scale(), 0.25);
    runtime.set_time_scale(std::numeric_limits<double>::quiet_NaN());
    EXPECT_DOUBLE_EQ(runtime.time_scale(), 0.25);
}

TEST(ProductRuntime, PauseAndStepAreDeterministicAtRuntimeBoundary) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    ProductTimePolicy policy{};
    policy.start_paused = true;

    ProductRuntime runtime;
    ASSERT_TRUE(runtime.start(config, policy).ok());

    RenderFrameView before;
    for (int attempt = 0; attempt < 100 && !runtime.acquire_render_frame(before); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(before);
    const auto initial_tick = before.current->header.tick;

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(runtime.stats().tick_count, initial_tick);

    runtime.step_one_tick();
    RenderFrameView after;
    for (int attempt = 0; attempt < 100; ++attempt) {
        (void)runtime.acquire_render_frame(after);
        if (runtime.stats().tick_count == initial_tick + 1) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    runtime.stop();
    EXPECT_EQ(runtime.stats().tick_count, initial_tick + 1);
}

TEST(ProductRuntime, AsyncInspectEntityAndBrainReturnsLiveAffinityState) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;
    config.telemetry_enabled = false;
    config.overrides.initial_population = 12U;
    config.raw_overrides = {{"EVOL_INITIAL_BRAIN_KIND", "affinity", "test"}};

    ProductTimePolicy policy{};
    policy.start_paused = true;
    policy.snapshot_every_n_ticks = 1;

    ProductRuntime runtime;
    ASSERT_TRUE(runtime.start(config, policy).ok());
    RenderFrameView frame;
    ASSERT_TRUE(wait_for_frame(runtime, frame, 0));
    ASSERT_FALSE(frame.current->world.creatures.empty());
    const StableId id = frame.current->world.creatures.front().id;
    EXPECT_EQ(runtime.latest_inspected_entity(), 0U);
    EXPECT_FALSE(runtime.latest_brain_inspection().has_value());

    // Paused: the sim thread answers a new selection between ticks.
    runtime.set_inspected_entity(id);
    for (int attempt = 0; attempt < 200 && runtime.latest_inspected_entity() != id; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_EQ(runtime.latest_inspected_entity(), id);
    const auto entity = runtime.latest_entity_inspection();
    ASSERT_TRUE(entity.has_value());
    EXPECT_EQ(entity->id, id);
    const auto paused_brain = runtime.latest_brain_inspection();
    ASSERT_TRUE(paused_brain.has_value());
    EXPECT_EQ(paused_brain->id, id);
    EXPECT_EQ(paused_brain->nodes.size(), 20U);

    // Running: each published snapshot refreshes it. The live state must match a synchronous twin
    // that nobody inspected, which also shows inspection leaves the simulation untouched.
    constexpr std::uint64_t kTicks = 30;
    for (std::uint64_t t = 0; t < kTicks; ++t) runtime.step_one_tick();
    EvolutionSim twin(config);
    twin.tick_n(kTicks);
    const auto expected = twin.inspect_brain(id);
    ASSERT_TRUE(expected.has_value());
    const auto matches = [&](const std::optional<BrainInspection>& brain) {
        if (!brain.has_value() || brain->nodes.size() != expected->nodes.size()) return false;
        for (std::size_t n = 0; n < brain->nodes.size(); ++n) {
            if (brain->nodes[n].activation != expected->nodes[n].activation) return false;
        }
        return brain->modulators == expected->modulators;
    };
    bool live = false;
    for (int attempt = 0; attempt < 500 && !live; ++attempt) {
        live = runtime.stats().tick_count == kTicks && matches(runtime.latest_brain_inspection());
        if (!live) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_TRUE(live) << "inspection never caught up with tick " << kTicks;
    EXPECT_FALSE(matches(paused_brain)) << "30 ticks left every neuron where it was";

    runtime.set_inspected_entity(0);
    for (int attempt = 0; attempt < 200 && runtime.latest_inspected_entity() != 0; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT_FALSE(runtime.latest_entity_inspection().has_value());
    runtime.stop();
}

TEST(ProductRuntime, QueuesCommandsThroughRuntimeBoundary) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    ProductTimePolicy policy{};
    policy.start_paused = true;

    ProductRuntime runtime;
    ASSERT_TRUE(runtime.start(config, policy).ok());

    RenderFrameView before;
    for (int attempt = 0; attempt < 100 && !runtime.acquire_render_frame(before); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_TRUE(before);
    ASSERT_FALSE(before.current->world.creatures.empty());
    const auto target_id = before.current->world.creatures.front().id;

    ProductCommand command{};
    command.sim_command.type = SimCommandType::KillEntity;
    command.sim_command.target = target_id;
    EXPECT_NE(runtime.submit_command(command), 0U);

    runtime.step_one_tick();

    RenderFrameView after;
    for (int attempt = 0; attempt < 100; ++attempt) {
        (void)runtime.acquire_render_frame(after);
        if (after && after.current->header.tick > before.current->header.tick) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    runtime.stop();
    ASSERT_TRUE(after);
    EXPECT_LT(after.current->world.creatures.size(), before.current->world.creatures.size());
    EXPECT_EQ(runtime.stats().submitted_commands, 1U);
}

TEST(ProductRuntime, RetainsCommandsUntilTheirTargetTick) {
    SimConfig config{};
    config.scenario_name = "profile";
    config.serial_jobs = true;

    ProductTimePolicy policy{};
    policy.start_paused = true;
    policy.snapshot_every_n_ticks = 1;

    ProductRuntime runtime;
    ASSERT_TRUE(runtime.start(config, policy).ok());

    RenderFrameView frame;
    ASSERT_TRUE(wait_for_frame(runtime, frame));
    const std::uint64_t initial_tick = frame.current->header.tick;
    ASSERT_FALSE(frame.current->world.creatures.empty());
    const auto target_id = frame.current->world.creatures.front().id;
    const std::size_t initial_creature_count = frame.current->world.creatures.size();
    const std::uint64_t target_tick = initial_tick + 4;

    ProductCommand command{};
    command.target_tick = target_tick;
    command.sim_command.type = SimCommandType::KillEntity;
    command.sim_command.target = target_id;
    EXPECT_NE(runtime.submit_command(command), 0U);

    for (std::uint64_t tick = initial_tick + 1; tick < target_tick; ++tick) {
        runtime.step_one_tick();
        ASSERT_TRUE(wait_for_frame(runtime, frame, tick));
        EXPECT_EQ(runtime.stats().submitted_commands, 0U) << "tick " << tick;
    }

    runtime.step_one_tick();
    ASSERT_TRUE(wait_for_frame(runtime, frame, target_tick));
    EXPECT_EQ(runtime.stats().submitted_commands, 1U);
    EXPECT_LT(frame.current->world.creatures.size(), initial_creature_count);

    runtime.stop();
}

TEST(SnapshotRingBuffer, HeldSnapshotsRemainImmutableAfterLaterPublishes) {
    SnapshotRingBuffer snapshots;

    auto first = snapshots.acquire_write_slot();
    ASSERT_TRUE(first);
    first->header.snapshot_seq = 1;
    first->header.tick = 10;
    first->world.creatures.push_back(CreatureRenderInstance{.id = 101});
    snapshots.publish(first);

    RenderFrameView held;
    ASSERT_TRUE(snapshots.acquire_latest(held));
    ASSERT_TRUE(held.current);
    ASSERT_EQ(held.current->header.tick, 10U);
    ASSERT_EQ(held.current->world.creatures.size(), 1U);

    auto second = snapshots.acquire_write_slot();
    ASSERT_TRUE(second);
    second->header.snapshot_seq = 2;
    second->header.tick = 11;
    second->world.creatures.push_back(CreatureRenderInstance{.id = 202});
    second->world.creatures.push_back(CreatureRenderInstance{.id = 303});
    snapshots.publish(second);

    EXPECT_EQ(held.current->header.tick, 10U);
    ASSERT_EQ(held.current->world.creatures.size(), 1U);
    EXPECT_EQ(held.current->world.creatures.front().id, 101U);
}

TEST(SnapshotRingBuffer, SkipsWriteSlotWhenAllSlotsAreHeld) {
    SnapshotRingBuffer snapshots;

    std::vector<std::shared_ptr<RenderSnapshot>> held_writes;
    held_writes.reserve(SnapshotRingBuffer::kSlotCount);
    for (std::size_t i = 0; i < SnapshotRingBuffer::kSlotCount; ++i) {
        auto slot = snapshots.acquire_write_slot();
        ASSERT_TRUE(slot) << "slot " << i;
        held_writes.push_back(std::move(slot));
    }

    EXPECT_FALSE(snapshots.acquire_write_slot());
}

TEST(SnapshotRingBuffer, PresentationAlphaClampsToPublishedPair) {
    SnapshotRingBuffer snapshots;

    auto previous = snapshots.acquire_write_slot();
    ASSERT_TRUE(previous);
    previous->header.sim_time_s = 1.0;
    snapshots.publish(previous);

    auto current = snapshots.acquire_write_slot();
    ASSERT_TRUE(current);
    current->header.sim_time_s = 2.0;
    snapshots.publish(current);

    RenderFrameView frame;
    ASSERT_TRUE(snapshots.acquire_latest(frame, 0.5));
    EXPECT_FLOAT_EQ(frame.alpha, 0.0F);
    EXPECT_TRUE(frame.has_pair);

    ASSERT_TRUE(snapshots.acquire_latest(frame, 1.25));
    EXPECT_FLOAT_EQ(frame.alpha, 0.25F);

    ASSERT_TRUE(snapshots.acquire_latest(frame, 3.0));
    EXPECT_FLOAT_EQ(frame.alpha, 1.0F);
}

TEST(ProductRuntime, SameCommandLogProducesSameSnapshotHashes) {
    std::vector<ProductCommand> commands;

    ProductCommand spawn_a{};
    spawn_a.target_tick = 1;
    spawn_a.sim_command.type = SimCommandType::SpawnPlant;
    spawn_a.sim_command.world_position = sim::Vec3{4.0, 0.0, 4.0};
    spawn_a.sim_command.species_id = 1U;
    spawn_a.sim_command.amount = 7.5;
    commands.push_back(spawn_a);

    ProductCommand spawn_b{};
    spawn_b.target_tick = 3;
    spawn_b.sim_command.type = SimCommandType::SpawnPlant;
    spawn_b.sim_command.world_position = sim::Vec3{8.0, 0.0, 4.0};
    spawn_b.sim_command.species_id = 2U;
    spawn_b.sim_command.amount = 3.0;
    commands.push_back(spawn_b);

    const auto first = run_replay_hashes(commands, 5);
    const auto second = run_replay_hashes(commands, 5);

    ASSERT_EQ(first.size(), second.size());
    EXPECT_EQ(first, second);
}

TEST(ProductRuntime, SnapshotHashIgnoresSequenceButCapturesWorldAndDiffState) {
    RenderSnapshot a{};
    a.header.snapshot_seq = 1;
    a.header.tick = 10;
    a.header.sim_time_s = 1.0;
    a.world.tick_count = 10;
    a.world.sim_time = 1.0;
    a.world.creatures.push_back(CreatureRenderInstance{
        .id = 11,
        .position = sim::Vec3{1.0, 0.0, 2.0},
        .energy_fraction = 0.75,
        .species_id = 2,
    });
    a.diff.full_refresh = false;
    a.diff.dirty_creature_ranges.push_back(DirtyRange{0, 1});

    RenderSnapshot b = a;
    b.header.snapshot_seq = 99;
    EXPECT_EQ(hash_render_snapshot(a), hash_render_snapshot(b));

    b.world.creatures.front().energy_fraction = 0.25;
    EXPECT_NE(hash_render_snapshot(a), hash_render_snapshot(b));
}

}  // namespace evolution::sim_api
