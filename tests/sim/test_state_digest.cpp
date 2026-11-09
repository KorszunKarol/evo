#include <gtest/gtest.h>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/disease.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"

#include <cmath>
#include <limits>

#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/state_digest.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/genetics/brain_neat.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/scheduler.h"
#include "evolution/sim/environment/water_ecology_system.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/stats_system.h"
#include "evolution/sim/digestion_system.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/simulation_app.h"
#include <stdexcept>
#include "evolution/sim/physics_system.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/reproduction_system.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/environment/feeding_system.h"

using namespace evolution::sim;

TEST(StateDigest, PreservesExactFloatingPointAndSequenceBoundaries) {
    StateDigestBuilder original, changed, positive_zero, negative_zero;
    original.add(1.0);
    changed.add(std::nextafter(1.0, 2.0));
    EXPECT_NE(original.finish(), changed.finish());
    positive_zero.add(0.0);
    negative_zero.add(-0.0);
    EXPECT_NE(positive_zero.finish(), negative_zero.finish());

    StateDigestBuilder left, right;
    left.fields(std::string("ab"), std::string("c"));
    right.fields(std::string("a"), std::string("bc"));
    EXPECT_NE(left.finish(), right.finish());
    EXPECT_EQ(left.finish().hex().size(), 32U);
}

TEST(StateDigest, IgnoresCapacityButDetectsNestedMemoryChanges) {
    entt::registry registry;
    const auto entity = registry.create();
    registry.emplace<EntityStableIdComponent>(entity, EntityStableId{42});
    auto& lifecycle = registry.emplace<LifecycleComponent>(entity);
    lifecycle.gate_multipliers = {0.1, 0.2};
    auto& memory = registry.emplace<PatchMemoryComponent>(entity);
    memory.slots[3].last_position.x = 0.1;
    auto& brain = registry.emplace<BrainRuntimeMemoryComponent>(entity);
    brain.hidden[7] = 0.3;
    const auto expected = digest_registry_state(registry);
    lifecycle.gate_multipliers.reserve(100);
    EXPECT_EQ(digest_registry_state(registry), expected);
    brain.hidden[7] = std::nextafter(0.3, 1.0);
    EXPECT_NE(digest_registry_state(registry), expected);
    brain.hidden[7] = 0.3;
    memory.slots[3].last_position.x = std::nextafter(0.1, 1.0);
    EXPECT_NE(digest_registry_state(registry), expected);
}

TEST(StateDigest, DetectsTagPresenceAndDeadPlantState) {
    entt::registry registry;
    const auto entity = registry.create();
    auto& plant = registry.emplace<PlantComponent>(entity);
    plant.alive = false;
    const auto expected = digest_registry_state(registry);
    plant.resprout_reserve_nitrogen += 0.1;
    EXPECT_NE(digest_registry_state(registry), expected);
    plant.resprout_reserve_nitrogen -= 0.1;
    registry.emplace<HerbivoreTag>(entity);
    EXPECT_NE(digest_registry_state(registry), expected);
    registry.remove<HerbivoreTag>(entity);
    EXPECT_EQ(digest_registry_state(registry), expected);
}

TEST(StateDigest, RejectsUnknownPopulatedComponents) {
    struct UnregisteredScientificState { double energy; };
    entt::registry registry;
    const auto entity = registry.create();
    registry.emplace<UnregisteredScientificState>(entity, 1.0);
    EXPECT_THROW(digest_registry_state(registry), std::runtime_error);
    registry.remove<UnregisteredScientificState>(entity);
    EXPECT_NO_THROW(digest_registry_state(registry));
}

TEST(StateDigest, DetectsPoolOrderThatCanChangeReductionResults) {
    entt::registry registry;
    const auto a = registry.create();
    const auto b = registry.create();
    registry.emplace<TransformComponent>(a, Vec3{0.1, 0.2, 0.3});
    registry.emplace<TransformComponent>(b, Vec3{0.4, 0.5, 0.6});
    const auto expected = digest_registry_state(registry);
    registry.sort<TransformComponent>([](entt::entity left, entt::entity right) {
        return entt::to_integral(left) < entt::to_integral(right);
    });
    EXPECT_NE(digest_registry_state(registry), expected);
}

TEST(StateDigest, DetectsLiveDecisionAndPerceptionCacheChanges) {
    entt::registry registry;
    const auto entity = registry.create();
    RuntimeAiState ai;
    const auto empty = digest_live_ai_state(registry, ai);
    auto& decision = ai.decisions.get_or_create(entity);
    EXPECT_NE(digest_live_ai_state(registry, ai), empty);
    auto& perception = ai.perception.get_or_create(entity);
    const auto expected = digest_live_ai_state(registry, ai);
    decision.meta.age_s = std::nextafter(0.0, 1.0);
    EXPECT_NE(digest_live_ai_state(registry, ai), expected);
    decision.meta.age_s = 0.0;
    perception.memory_danger_gradient_magnitude = 0.1;
    EXPECT_NE(digest_live_ai_state(registry, ai), expected);
    registry.destroy(entity);
    EXPECT_EQ(digest_live_ai_state(registry, ai), digest_live_ai_state(registry, RuntimeAiState{}));
}

namespace {
template <typename Owner>
StateDigest environment_digest(const Owner& owner) {
    StateDigestBuilder digest;
    owner.append_state_digest(digest);
    return digest.finish();
}
}  // namespace

TEST(EnvironmentStateDigest, DetectsSoilChemistryAndPendingWaterWork) {
    SoilVolume soil(SoilVolumeConfig{.width = 4, .height = 1, .depth = 4});
    const auto initial = environment_digest(soil);
    (void)soil.mean_nitrogen();
    EXPECT_EQ(environment_digest(soil), initial);
    soil.at(1, 0, 1).ph = std::nextafter(7.0F, 8.0F);
    EXPECT_NE(environment_digest(soil), initial);
    const auto chemistry = environment_digest(soil);
    soil.mark_soil_water_active_region(Vec3{1.0, 0.0, 1.0});
    EXPECT_NE(environment_digest(soil), chemistry);
}

TEST(EnvironmentStateDigest, RetainsBiomeCachesConsumedWithoutRecomputation) {
    TerrainConfig terrain_config;
    terrain_config.width_cells = terrain_config.height_cells = 8;
    Terrain terrain(terrain_config);
    BiomeConfig biome_config;
    biome_config.width_cells = biome_config.height_cells = 8;
    BiomeMap biomes(biome_config, terrain);

    SoilVolume soil_volume(SoilVolumeConfig{.width = 4, .height = 1, .depth = 4});
    const auto volume_before = environment_digest(soil_volume);
    soil_volume.precompute_biome_indices(biomes);
    EXPECT_NE(environment_digest(soil_volume), volume_before);
}

TEST(EnvironmentStateDigest, MemoryIgnoresReportingCountersButRetainsTraces) {
    EcologicalMemoryConfig config;
    config.enabled = true;
    config.width_cells = config.height_cells = 4;
    EcologicalMemoryField memory(config);
    const auto initial = environment_digest(memory);
    memory.deposit(EcologicalMemoryTrace::Danger, Vec3{1, 0, 1}, 0.5);
    const auto deposited = environment_digest(memory);
    EXPECT_NE(deposited, initial);
    memory.record_perception_sample();
    memory.record_plant_sample();
    (void)memory.summarize_and_reset_interval(3.0);
    EXPECT_EQ(environment_digest(memory), deposited);
    config.telemetry_interval_ticks += 10;
    EcologicalMemoryField other_reporting_cadence(config);
    EXPECT_EQ(environment_digest(other_reporting_cadence), initial);
}

TEST(EnvironmentStateDigest, PatchPendingImpactsAreScientificAndReportsAreNot) {
    PatchEcologyConfig config;
    config.enabled = true;
    EcoPatchGrid patches(config);
    patches.resize_for_world(16, 16);
    const auto initial = environment_digest(patches);
    patches.queue_impact(PatchImpact{.patch_id = 0, .kind = PatchImpactKind::Graze,
                                    .amount_milli = 1000, .energy_milli = 5000});
    EXPECT_NE(environment_digest(patches), initial);
    patches.apply_queued_impacts();
    const auto applied = environment_digest(patches);
    (void)patches.collect_telemetry(1, 1.0 / 60, 4);
    patches.clear_interval_counters();
    EXPECT_EQ(environment_digest(patches), applied);
    patches.record_consumer_demand(Vec3{1, 0, 1}, 0.5);
    EXPECT_NE(environment_digest(patches), applied);
}

TEST(EnvironmentStateDigest, WorldOwnerPresenceAndTerrainSamplesAreCovered) {
    SimulationWorld world;
    const auto empty = digest_environment_state(world);
    TerrainConfig config;
    config.width_cells = config.height_cells = 8;
    world.set_terrain(std::make_unique<Terrain>(config));
    const auto present = digest_environment_state(world);
    EXPECT_NE(present, empty);
    config.seed += 1;
    world.set_terrain(std::make_unique<Terrain>(config));
    EXPECT_NE(digest_environment_state(world), present);
}

TEST(LineageStateDigest, IgnoresMapInsertionOrderButDetectsHistory) {
    LineageRegistry first, second;
    first.record_birth(17);
    first.record_birth(29);
    second.record_birth(29);
    second.record_birth(17);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    const auto before = environment_digest(first);
    first.record_maturity(17);
    EXPECT_NE(environment_digest(first), before);
    second.record_maturity(17);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    EcologicalFitnessLedgerComponent ledger{};
    first.record_death(17, ledger);
    EXPECT_NE(environment_digest(first), environment_digest(second));
}

TEST(LineageStateDigest, DetectsFounderAndChildAllocation) {
    LineageRegistry registry;
    const auto empty = environment_digest(registry);
    const auto founder = registry.create_founder(7);
    EXPECT_NE(environment_digest(registry), empty);
    const auto established = environment_digest(registry);
    EXPECT_EQ(registry.create_founder(7), founder);
    EXPECT_EQ(environment_digest(registry), established);
    (void)registry.create_child(founder, 0, 8);
    EXPECT_NE(environment_digest(registry), established);
}

TEST(WorldControlStateDigest, DetectsPopulationHistory) {
    entt::registry registry;
    SimulationWorld world(registry);
    world.ensure_population_state(PopulationConfig{});
    const auto initial = digest_world_control_state(world);
    world.population_monitor()->below_min_streak_ticks++;
    EXPECT_NE(digest_world_control_state(world), initial);
    world.population_monitor()->below_min_streak_ticks--;
    EXPECT_EQ(digest_world_control_state(world), initial);
    world.population_event_counters()->births_total++;
    EXPECT_NE(digest_world_control_state(world), initial);
}

TEST(WorldControlStateDigest, DetectsConfigurationAndPresence) {
    entt::registry registry;
    SimulationWorld world(registry);
    const auto initial = digest_world_control_state(world);
    world.set_evolution_tuning(std::make_unique<EvolutionTuning>());
    EXPECT_NE(digest_world_control_state(world), initial);
    const auto configured = digest_world_control_state(world);
    world.evolution_tuning()->enable_option_persistence = false;
    EXPECT_NE(digest_world_control_state(world), configured);
    world.evolution_tuning()->enable_option_persistence = true;
}

TEST(WorldControlStateDigest, PreservesAllocatorWithoutInitializingIt) {
    entt::registry first_registry, second_registry;
    SimulationWorld first(first_registry), second(second_registry);
    const auto initial = digest_world_control_state(first);
    EXPECT_EQ(digest_world_control_state(first), initial);
    EXPECT_EQ(digest_world_control_state(second), initial);
    const auto first_entity = first.create_entity();
    const auto second_entity = second.create_entity();
    EXPECT_EQ(first_registry.get<EntityStableIdComponent>(first_entity).id,
              second_registry.get<EntityStableIdComponent>(second_entity).id);
    EXPECT_EQ(digest_world_control_state(first), digest_world_control_state(second));
    // A high imported ID advances allocation even after that entity is removed.
    first_registry.get<EntityStableIdComponent>(first_entity).id = 100;
    (void)first.assign_stable_id(first_entity);
    first_registry.destroy(first_entity);
    second_registry.destroy(second_entity);
    EXPECT_NE(digest_world_control_state(first), digest_world_control_state(second));
}

TEST(SystemStateDigest, RetainsRecurrentBrainValuesAndReset) {
    using namespace evolution::genome;
    flatbuffers::FlatBufferBuilder builder;
    std::vector<flatbuffers::Offset<NeatNode>> nodes{
        CreateNeatNode(builder, 0, NodeType::Input, 0.0F, Activation::Linear),
        CreateNeatNode(builder, 1, NodeType::Output, 0.0F, Activation::Linear)};
    std::vector<flatbuffers::Offset<NeatConn>> connections{
        CreateNeatConn(builder, 0, 1, 1.0F, true, 0, false),
        CreateNeatConn(builder, 1, 1, 0.5F, true, 1, true)};
    const auto network = CreateNEAT(builder, 1, 1, builder.CreateVector(nodes),
                                    builder.CreateVector(connections), 60.0F);
    builder.Finish(network);
    evolution::genetics::BrainNeat first(*flatbuffers::GetRoot<NEAT>(builder.GetBufferPointer()));
    evolution::genetics::BrainNeat second = first;
    const auto initial = environment_digest(first);
    std::array<double, 1> input{1.0}, output{};
    first.evaluate(input, output);
    EXPECT_DOUBLE_EQ(output[0], 1.0);
    EXPECT_NE(environment_digest(first), initial);
    first.evaluate(input, output);
    EXPECT_DOUBLE_EQ(output[0], 1.5);
    EXPECT_NE(environment_digest(first), environment_digest(second));
    first.reset_state();
    EXPECT_EQ(environment_digest(first), initial);
}

TEST(SystemStateDigest, RetainsSeedingEngineAndSoilConfiguration) {
    PlantSeedingSystem first(7), second(7);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    first.reseed(8);
    EXPECT_NE(environment_digest(first), environment_digest(second));
    first.reseed(7);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    SoilSystem soil;
    const auto initial = environment_digest(soil);
    soil.set_tick_interval(0.5);
    EXPECT_NE(environment_digest(soil), initial);
}

namespace {
class DigestTestSystem final : public ISystem {
public:
    explicit DigestTestSystem(bool observer = false) : observer_(observer) {}
    void tick(SimulationContext&) override {}
    std::string_view name() const override { return "telemetry"; }
    StateDigestCoverage append_state_digest(StateDigestBuilder&) const override {
        return observer_ ? StateDigestCoverage::Observer : StateDigestCoverage::Uncovered;
    }
private:
    bool observer_;
};
}

TEST(SystemStateDigest, CoversScheduleHistoryAndMarksUnknownOwners) {
    Scheduler first, second;
    first.add_system(std::make_unique<DigestTestSystem>());
    second.add_system(std::make_unique<DigestTestSystem>());
    EXPECT_EQ(first.state_digests(), second.state_digests());
    ASSERT_EQ(first.state_digests().size(), 2);
    EXPECT_TRUE(first.state_digests()[0].name.ends_with("_uncovered"));
    entt::registry registry;
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    first.tick_systems(context);
    EXPECT_NE(first.state_digests(), second.state_digests());
    Scheduler empty, observer;
    observer.add_system(std::make_unique<DigestTestSystem>(true));
    EXPECT_EQ(empty.state_digests(), observer.state_digests());
}

TEST(SystemStateDigest, RetainsSoilAndPopulationTickHistory) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilSystem soil(0.0, 0.0);
    soil.set_tick_interval(1.0);
    const auto initial = environment_digest(soil);
    for (std::size_t tick = 0; tick < 3; ++tick) {
        SimulationContext context(registry, 0.25, tick * 0.25, tick,
                                  FramePhase::WorldUpdate, nullptr, &world);
        soil.tick(context);
    }
    EXPECT_NE(environment_digest(soil), initial);
    SimulationContext due(registry, 0.25, 0.75, 3, FramePhase::WorldUpdate, nullptr, &world);
    soil.tick(due);
    EXPECT_EQ(environment_digest(soil), initial);
    PopulationSystem population(PopulationConfig{});
    const auto before_population = environment_digest(population);
    population.tick(due);
    EXPECT_NE(environment_digest(population), before_population);
}

TEST(SystemStateDigest, RetainsWaterCacheAndCadenceWithoutPointerAddresses) {
    entt::registry a, b;
    SimulationWorld first_world(a), second_world(b);
    TerrainConfig terrain_config{};
    terrain_config.width_cells = terrain_config.height_cells = 8;
    Terrain terrain(terrain_config);
    WaterConfig water_config{};
    water_config.width_cells = water_config.height_cells = 8;
    SoilVolumeConfig soil_config{};
    soil_config.width = soil_config.depth = 4;
    soil_config.height = 1;
    for (auto* world : {&first_world, &second_world}) {
        world->set_soil_volume(std::make_unique<SoilVolume>(soil_config));
        world->set_water_map(std::make_unique<WaterMap>(water_config, terrain));
    }
    PlantWaterEcologyConfig config{};
    config.enabled = true;
    config.soil_update_interval_ticks = 4;
    SoilWaterSystem first(config), second(config);
    const auto initial = environment_digest(first);
    SimulationContext first_tick(a, 0.125, 0.0, 0, FramePhase::WorldUpdate, nullptr, &first_world);
    SimulationContext second_tick(b, 0.125, 0.0, 0, FramePhase::WorldUpdate, nullptr, &second_world);
    first.tick(first_tick);
    second.tick(second_tick);
    EXPECT_NE(environment_digest(first), initial);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    first.tick(first_tick);
    EXPECT_NE(environment_digest(first), environment_digest(second));
    second_world.set_water_map(std::make_unique<WaterMap>(water_config, terrain));
    second.tick(second_tick);
    // Same cadence and field values, different cache revision after replacement.
    EXPECT_NE(environment_digest(first), environment_digest(second));
}

TEST(SystemStateDigest, DetectsSystemSpecificConfiguration) {
    EXPECT_NE(environment_digest(MotorSystem(90.0)), environment_digest(MotorSystem(91.0)));
    EXPECT_NE(environment_digest(MetabolismSystem(true)), environment_digest(MetabolismSystem(false)));
    EXPECT_NE(environment_digest(DerivedStateRefreshSystem(DerivedStateRefreshSystem::Mode::SpatialOnly, {}, 1, 1)),
              environment_digest(DerivedStateRefreshSystem(DerivedStateRefreshSystem::Mode::SpatialOnly, {}, 2, 1)));
    EXPECT_NE(environment_digest(HydrationSystem(CreatureHydrationConfig{.drink_rate = 1.0})),
              environment_digest(HydrationSystem(CreatureHydrationConfig{.drink_rate = 2.0})));
    EXPECT_NE(environment_digest(PlantGrowthSystem(1.0)), environment_digest(PlantGrowthSystem(2.0)));
}

TEST(SystemStateDigest, VisionAndFeedingRetainScientificSettingsOnly) {
    const auto vision = environment_digest(VisionSystem{});
    EXPECT_NE(vision, environment_digest(VisionSystem({.interval_ticks = 2})));
    EXPECT_NE(vision, environment_digest(VisionSystem({.bucket_salt = 7})));
    EXPECT_NE(vision, environment_digest(VisionSystem({.max_snapshot_age_s = 0.5})));
    EXPECT_EQ(vision, environment_digest(VisionSystem({.parallel_min_entities = 1, .parallel_grain_size = 64})));

    const auto feeding = environment_digest(FeedingSystem{});
    EXPECT_NE(feeding, environment_digest(FeedingSystem({.predation_damage_scale = 2.0})));
    EXPECT_NE(feeding, environment_digest(FeedingSystem({.predation_conversion_efficiency_scale = 2.0})));
    EXPECT_NE(feeding, environment_digest(FeedingSystem({.pursuit_timeout_scale = 2.0})));
    EXPECT_NE(feeding, environment_digest(FeedingSystem({.attack_cooldown_scale = 2.0})));
    EXPECT_EQ(feeding, environment_digest(FeedingSystem({.enable_debug = false, .debug_interval_s = 9.0})));
    StateDigestBuilder digest;
    EXPECT_EQ(VisionSystem{}.append_state_digest(digest), StateDigestCoverage::Covered);
    EXPECT_EQ(FeedingSystem{}.append_state_digest(digest), StateDigestCoverage::Covered);
}

TEST(SystemStateDigest, StatsReportingIsAnExplicitObserver) {
    StateDigestBuilder digest;
    EXPECT_EQ(StatsSystem{}.append_state_digest(digest), StateDigestCoverage::Observer);
    EXPECT_EQ(PlantCleanupSystem{}.append_state_digest(digest), StateDigestCoverage::Covered);
    EXPECT_EQ(PatchImpactResolveSystem{}.append_state_digest(digest), StateDigestCoverage::Covered);
}

TEST(SystemStateDigest, ReproductionRetainsSeedConfigurationAndGates) {
    evolution::genetics::GenomeStorage storage;
    const auto initial = environment_digest(ReproductionSystem(storage, {}, 7));
    EXPECT_NE(initial, environment_digest(ReproductionSystem(storage, {}, 8)));
    EXPECT_NE(initial, environment_digest(ReproductionSystem(storage, {.mutation_rate_scale = 2.0}, 7)));
    ReproductionSystem system(storage, {}, 7);
    system.set_asexual_fallback(true);
    EXPECT_NE(initial, environment_digest(system));
    system.set_asexual_fallback(false);
    EXPECT_EQ(initial, environment_digest(system));
    system.set_freeze_evolution(true);
    EXPECT_NE(initial, environment_digest(system));
    system.set_freeze_evolution(false);
    system.set_density_gate_enabled(false);
    EXPECT_NE(initial, environment_digest(system));
    system.set_density_gate_enabled(true);
    system.set_min_successful_feeds(2);
    EXPECT_NE(initial, environment_digest(system));
    system.set_min_successful_feeds(0);
    system.set_recent_successful_feed_gate(2, 10);
    EXPECT_NE(initial, environment_digest(system));
    system.set_recent_successful_feed_gate(0, 0);
    system.set_require_brain_attributed_feeds(true);
    EXPECT_NE(initial, environment_digest(system));
    StateDigestBuilder digest;
    EXPECT_EQ(system.append_state_digest(digest), StateDigestCoverage::Covered);
}

TEST(SystemStateDigest, SpeciesRetainsIncrementalProgressBeforePublication) {
    evolution::genetics::GenomeStorage storage;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) (void)storage.create_random(seed);
    entt::registry registry;
    SimulationWorld world(registry);
    SimulationContext context(registry, 0.25, 0.0, 0, FramePhase::WorldUpdate, nullptr, &world);
    SpeciesIndexSystem first(storage, {}, 10, 3.0, 0.0, false, 1);
    SpeciesIndexSystem second(storage, {}, 10, 3.0, 0.0, false, 1);
    const auto initial = environment_digest(first);
    EXPECT_EQ(initial, environment_digest(second));
    first.tick(context);
    EXPECT_EQ(first.species_count(), 0U); // No labels published during this partial pass.
    EXPECT_NE(initial, environment_digest(first));
    second.tick(context);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    const auto partial = environment_digest(first);
    first.tick(context);
    EXPECT_EQ(first.species_count(), 0U);
    EXPECT_NE(partial, environment_digest(first));
    for (int tick = 0; tick < 2; ++tick) first.tick(context);
    EXPECT_GT(first.species_count(), 0U);
    for (int tick = 0; tick < 3; ++tick) second.tick(context);
    EXPECT_EQ(environment_digest(first), environment_digest(second));
    StateDigestBuilder digest;
    EXPECT_EQ(first.append_state_digest(digest), StateDigestCoverage::Covered);
}

TEST(SystemStateDigest, SpeciesRetainsCadenceAndExcludesLogging) {
    evolution::genetics::GenomeStorage storage;
    SpeciesIndexSystem first(storage, {}, 10, 3.0, 1.0, false);
    SpeciesIndexSystem verbose(storage, {}, 10, 3.0, 1.0, true);
    const auto initial = environment_digest(first);
    EXPECT_EQ(initial, environment_digest(verbose));
    EXPECT_NE(initial, environment_digest(SpeciesIndexSystem(storage, {}, 10, 4.0, 1.0)));
    entt::registry registry;
    SimulationWorld world(registry);
    SimulationContext context(registry, 0.25, 0.0, 0, FramePhase::WorldUpdate, nullptr, &world);
    first.tick(context);
    EXPECT_NE(initial, environment_digest(first));
}

class UncoveredPhysicsBackend final : public IPhysicsBackend {
public:
    void configure(const Config&) override {}
    void sync_from_registry(entt::registry&, const SimulationWorld&) override {}
    void step(entt::registry&, const SimulationWorld&, double) override {}
    std::optional<ContactEvent> raycast(const Vec3&, const Vec3&, double) const override { return {}; }
    std::span<const ContactEvent> contact_events() const override { return {}; }
    Stats stats() const override { return {}; }
};

TEST(SystemStateDigest, PhysicsDoesNotClaimCoverageForUnknownBackends) {
    PhysicsSystem unknown(std::make_unique<UncoveredPhysicsBackend>());
    PhysicsSystem covered(std::make_unique<SimplePhysicsBackend>(SimplePhysicsConfig{}));
    StateDigestBuilder digest;
    EXPECT_EQ(unknown.append_state_digest(digest), StateDigestCoverage::Uncovered);
    EXPECT_EQ(covered.append_state_digest(digest), StateDigestCoverage::Covered);
}

TEST(SystemStateDigest, PhysicsRetainsConfigurationAndGravityOverrides) {
    SimplePhysicsBackend backend(SimplePhysicsConfig{});
    const auto initial = environment_digest(backend);
    backend.set_gravity({1.0, -9.81, 0.0});
    EXPECT_NE(initial, environment_digest(backend));
    backend.set_gravity({0.0, -9.81, 0.0});
    EXPECT_EQ(initial, environment_digest(backend));
    backend.set_ground_height(2.0);
    EXPECT_NE(initial, environment_digest(backend));
    backend.set_ground_height(0.0);
    backend.configure({.solver_iterations = 12});
    EXPECT_NE(initial, environment_digest(backend));
    EXPECT_NE(initial, environment_digest(SimplePhysicsBackend({.enable_heightfield = false})));
}

TEST(SystemStateDigest, PhysicsRetainsContactsAcrossTicksAndDropsRebuiltScratch) {
    entt::registry registry;
    SimulationWorld world(registry);
    const auto entity = registry.create();
    registry.emplace<TransformComponent>(entity).position = {0.0, 0.25, 0.0};
    registry.emplace<ColliderComponent>(entity).sphere.radius = 0.5;
    SimplePhysicsBackend backend({.gravity = 0.0, .enable_heightfield = false});
    const auto initial = environment_digest(backend);
    backend.sync_from_registry(registry, world);
    EXPECT_EQ(initial, environment_digest(backend));
    backend.step(registry, world, 1.0 / 60.0);
    ASSERT_EQ(backend.contact_events().size(), 1U);
    EXPECT_TRUE(backend.contact_events()[0].begin);
    const auto begin = environment_digest(backend);
    EXPECT_NE(initial, begin);
    backend.sync_from_registry(registry, world);
    EXPECT_EQ(begin, environment_digest(backend));
    backend.step(registry, world, 1.0 / 60.0);
    ASSERT_EQ(backend.contact_events().size(), 1U);
    EXPECT_TRUE(backend.contact_events()[0].stay);
    EXPECT_NE(begin, environment_digest(backend));
    registry.get<TransformComponent>(entity).position.y = 5.0;
    backend.sync_from_registry(registry, world);
    backend.step(registry, world, 1.0 / 60.0);
    ASSERT_EQ(backend.contact_events().size(), 1U);
    EXPECT_TRUE(backend.contact_events()[0].end);
    EXPECT_EQ(initial, environment_digest(backend));
}

TEST(SystemStateDigest, DigestionAndAccountingDeclareCoverage) {
    StateDigestBuilder digest;
    EXPECT_EQ(DigestionSystem{}.append_state_digest(digest), StateDigestCoverage::Covered);
    EnergyAccountingSystem begin(EnergyAccountingSystem::Pass::BeginTick);
    EnergyAccountingSystem finalize(EnergyAccountingSystem::Pass::FinalizeTick);
    EXPECT_EQ(begin.append_state_digest(digest), StateDigestCoverage::Covered);
    EXPECT_EQ(finalize.append_state_digest(digest), StateDigestCoverage::Covered);
    EXPECT_NE(environment_digest(begin), environment_digest(finalize));
}

TEST(WorldControlStateDigest, RetainsEnergyAndNitrogenAccountingHistory) {
    entt::registry registry;
    SimulationWorld world(registry);
    auto& economy = world.energy_economy();
    const auto initial = digest_world_control_state(world);
    EXPECT_EQ(initial, digest_world_control_state(world));
    economy.begin_tick(0, {.creature_metabolic = 10.0}, {.soil_mineral = 5.0});
    EXPECT_NE(initial, digest_world_control_state(world));
    const auto opening = environment_digest(economy);
    economy.record_assimilation(2.0, 0.5);
    EXPECT_NE(opening, environment_digest(economy));
    const auto assimilation = environment_digest(economy);
    economy.record_reproductive_investment(1.0);
    EXPECT_NE(assimilation, environment_digest(economy));
    economy.finalize_tick({.creature_metabolic = 12.0}, {.soil_mineral = 5.5});
    const auto closing = environment_digest(economy);
    economy.begin_tick(1, {.creature_metabolic = 12.0}, {.soil_mineral = 5.5});
    EXPECT_NE(closing, environment_digest(economy));
    EnergyEconomyState fresh;
    fresh.begin_tick(1, {.creature_metabolic = 12.0}, {.soil_mineral = 5.5});
    EXPECT_NE(environment_digest(fresh), environment_digest(economy));
}

class PendingCommandSystem final : public ISystem {
public:
    void tick(SimulationContext& context) override { enqueue(context.commands()); }
    std::string_view name() const override { return "pending_command_test"; }
private:
    static void enqueue(FrameCommandBuffer& commands) {
        // Each apply leaves a mutation for a later pass, without modifying the
        // vector currently being traversed by apply.
        commands.queue_registry_mutation([&commands](entt::registry&) {
            commands.queue_creature_spawn([&commands](entt::registry&, entt::entity) {
                enqueue(commands);
                return false;
            });
        });
    }
};

TEST(SystemStateDigest, CompletedTickRejectsPendingCommands) {
    SimulationApp app;
    app.scheduler().add_system(std::make_unique<PendingCommandSystem>());
    EXPECT_THROW(app.tick(), std::logic_error);
    EXPECT_EQ(app.tick_count(), 0U);
    SimulationApp empty;
    EXPECT_NO_THROW(empty.tick());
    EXPECT_EQ(empty.tick_count(), 1U);
}

TEST(StateDigest, CoversDiseaseInheritanceMemoryInfectionAndConfiguration) {
    entt::registry registry;
    const auto entity = registry.create();
    auto& genes = registry.emplace<ImmunityComponent>(entity);
    auto& infection = registry.emplace<InfectionComponent>(entity);
    auto& memory = registry.emplace<ImmuneMemoryComponent>(entity);
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    auto& state = registry.ctx().emplace<DiseaseState>();
    auto baseline = digest_registry_state(registry);
    genes.receptors[1] = 42;
    EXPECT_NE(baseline, digest_registry_state(registry));
    baseline = digest_registry_state(registry);
    infection.strain.generation++;
    EXPECT_NE(baseline, digest_registry_state(registry));
    baseline = digest_registry_state(registry);
    infection.load = std::nextafter(infection.load, 1.0);
    EXPECT_NE(baseline, digest_registry_state(registry));
    baseline = digest_registry_state(registry);
    memory.next++;
    EXPECT_NE(baseline, digest_registry_state(registry));
    baseline = digest_registry_state(registry);
    config.spillover_rate = 0.01;
    EXPECT_NE(baseline, digest_registry_state(registry));
    baseline = digest_registry_state(registry);
    state.total_infections++;
    EXPECT_NE(baseline, digest_registry_state(registry));
}
