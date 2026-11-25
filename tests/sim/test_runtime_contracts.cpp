#include <algorithm>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/physics.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include <cmath>
#include <memory>

#include <gtest/gtest.h>

#include "evolution/sim/brain_inference_system.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/temporal_bucketer.h"
#include "evolution/genetics/brain_affinity.h"
#include "genome_generated.h"
#include "test_fixtures.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

class RuntimeContractsFixture final : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

namespace {

void refresh_derived_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

evolution::genetics::GenomeId create_reachable_food_eat_genome(evolution::genetics::GenomeStorage& storage) {
    evolution::genome::GenomeT genome{};
    genome.version = 1;
    genome.generation = 0;
    genome.rng_seed = 0xF00D5EEDU;
    genome.body = std::make_unique<evolution::genome::BodyT>();
    genome.body->shape = evolution::genome::ShapeType::CapsuleY;
    genome.body->size = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->size->x = static_cast<float>(0.45 * evolution::genetics::kBodyLengthScale);
    genome.body->size->y = static_cast<float>(0.60 * evolution::genetics::kBodyLengthScale);
    genome.body->mass_density = 500.0f;
    genome.body->color = std::make_unique<evolution::genome::Vec3FT>();
    genome.body->color->x = 0.35f;
    genome.body->color->y = 0.65f;
    genome.body->color->z = 0.25f;

    evolution::genetics::Pcg32 rng(genome.rng_seed);
    genome.affinity = std::make_unique<evolution::genome::AffinityBrainT>(
        evolution::genetics::CreateFounderAffinityBrain(rng, false));
    return storage.insert(std::move(genome));
}

}  // namespace

TEST(RuntimeContracts, PerceptionCacheRejectsStaleGenerationAndResetsReusedSlot) {
    entt::registry registry;
    PerceptionCache cache;
    const entt::entity original = registry.create();
    auto& original_snapshot = cache.get_or_create(original);
    original_snapshot.meta.valid = true;
    original_snapshot.active_ray_count = 17;
    original_snapshot.threat_present = true;

    registry.destroy(original);
    const entt::entity reused = registry.create();
    ASSERT_EQ(entt::to_entity(reused), entt::to_entity(original));
    ASSERT_NE(reused, original);

    EXPECT_EQ(cache.try_get(reused), nullptr);
    auto& reused_snapshot = cache.get_or_create(reused);
    EXPECT_FALSE(reused_snapshot.meta.valid);
    EXPECT_EQ(reused_snapshot.active_ray_count, 0U);
    EXPECT_FALSE(reused_snapshot.threat_present);
    EXPECT_EQ(cache.try_get(original), nullptr);
    EXPECT_EQ(cache.try_get(reused), &reused_snapshot);
}

TEST(RuntimeContracts, DecisionBufferRejectsStaleGenerationAndResetsReusedSlot) {
    entt::registry registry;
    DecisionBuffer decisions;
    const entt::entity original = registry.create();
    auto& original_decision = decisions.get_or_create(original);
    original_decision.valid = true;
    original_decision.eat = true;
    original_decision.throttle = 0.75;

    registry.destroy(original);
    const entt::entity reused = registry.create();
    ASSERT_EQ(entt::to_entity(reused), entt::to_entity(original));
    ASSERT_NE(reused, original);

    EXPECT_EQ(decisions.try_get(reused), nullptr);
    EXPECT_EQ(decisions.try_get_mut(reused), nullptr);
    auto& reused_decision = decisions.get_or_create(reused);
    EXPECT_FALSE(reused_decision.valid);
    EXPECT_FALSE(reused_decision.eat);
    EXPECT_DOUBLE_EQ(reused_decision.throttle, 0.0);
    EXPECT_EQ(decisions.try_get(original), nullptr);
    EXPECT_EQ(decisions.try_get_mut(original), nullptr);
    EXPECT_EQ(decisions.try_get(reused), &reused_decision);
    EXPECT_EQ(decisions.try_get_mut(reused), &reused_decision);
}

TEST(RuntimeContracts, WorldTimeFromSimulationApp) {
    SimulationApp app;
    EXPECT_EQ(app.tick_count(), 0u);
    app.tick();
    EXPECT_EQ(app.tick_count(), 1u);
    EXPECT_GT(app.simulation_time(), 0.0);
}

TEST(RuntimeContracts, SimulationAppCapturesRuntimePerformanceSnapshot) {
    SimulationConfig config{};
    config.jobs.worker_count = 1;
    config.performance.summary_interval_ticks = 100;
    SimulationApp app(config);

    app.tick();

    const auto& snapshot = app.latest_performance();
    EXPECT_EQ(snapshot.tick, 0u);
    EXPECT_EQ(snapshot.jobs.worker_count, 1U);
    EXPECT_GE(snapshot.frame_ms, 0.0);
}

TEST(RuntimeContracts, AffinityPhenotypeBuildsAndRunsBrainInference) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    const auto genome_id = fixture.create_test_genome(1200001);
    const auto entity = fixture.spawn_herbivore(Vec3{}, genome_id);
    const auto& brain = registry.get<BrainComponent>(entity);
    EXPECT_EQ(brain.input_count, kBilateralInputCount);
    EXPECT_EQ(brain.output_count, kBilateralOutputCount);
    EXPECT_LE(registry.get<VisionComponent>(entity).num_rays, 16U);
    ASSERT_TRUE(registry.all_of<AffinityBrainStateComponent>(entity));

    RuntimeAiState ai_state;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::Decide, nullptr, &fixture.app().world(), &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    BrainInferenceSystem system(fixture.storage(), BrainInferenceSystem::Timing{});
    system.tick(context);
    const auto* decision = ai_state.decisions.try_get(entity);
    ASSERT_NE(decision, nullptr);
    EXPECT_TRUE(decision->valid);
    EXPECT_NE(registry.get<AffinityBrainStateComponent>(entity).last_energy_frac, -1.0F);
}

TEST(RuntimeContracts, LiveHerbivoreFoundersTurnTowardVisiblePlantsAndEatInReach) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    EvolutionTuning tuning{};
    tuning.enable_food_payoff_sensors = true;
    world.set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));

    constexpr std::size_t kFounderCount = 120;
    for (std::uint64_t seed = 1; seed <= kFounderCount; ++seed) {
        std::unique_ptr<evolution::genome::GenomeT> genome(storage.get(storage.create_random(4'000'000U + seed))->UnPack());
        evolution::genetics::Pcg32 rng(seed);
        *genome->affinity = evolution::genetics::CreateFounderAffinityBrain(rng, false);
        const auto genome_id = storage.insert(std::move(*genome));
        const auto entity = registry.create();
        const auto build = evolution::genetics::PhenotypeBuilder::build(
            genome_id, registry, entity, storage, &world);
        ASSERT_TRUE(build.ok) << build.msg;
        registry.emplace_or_replace<DietComponent>(
            entity, DietComponent{DietType::Herbivore});
        registry.emplace_or_replace<HerbivoreTag>(entity);
        registry.remove<CarnivoreTag>(entity);
        registry.get<HeadingComponent>(entity).forward = Vec3{1.0, 0.0, 0.0};
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        metabolism.energy = metabolism.max_energy * 0.35;
        registry.get<BrainComponent>(entity).update_interval = 0.0;
    }

    RuntimeAiState ai_state;
    SimulationContext context(
        registry, 1.0 / 60.0, 17.0 / 60.0, 17, FramePhase::Decide,
        nullptr, &world, &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    for (const auto entity : registry.view<BrainComponent>()) {
        auto& perception = ai_state.perception.get_or_create(entity);
        perception.meta.valid = true;
        perception.meta.fresh_this_tick = true;
        perception.meta.last_update_tick = 17;
        perception.active_ray_count = 4;
        perception.vision_rays[3] = VisionRaySample{
            .distance_normalized = 0.1, .hit_type = VisionHitType::Plant};
    }

    BrainInferenceSystem brain(
        storage,
        BrainInferenceSystem::Timing{
            .interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain.tick(context);

    for (const auto entity : registry.view<BrainComponent>()) {
        const auto* decision = ai_state.decisions.try_get(entity);
        ASSERT_NE(decision, nullptr);
        EXPECT_GT(decision->turn, 0.0);
        EXPECT_FALSE(decision->eat);
    }

    SimulationContext eat_context(
        registry, 1.0 / 60.0, 18.0 / 60.0, 18, FramePhase::Decide,
        nullptr, &world, &ai_state);
    eat_context.prepare_caches();
    eat_context.begin_ai_tick();
    for (const auto entity : registry.view<BrainComponent>()) {
        auto& perception = ai_state.perception.get_or_create(entity);
        perception.meta.valid = true;
        perception.meta.fresh_this_tick = true;
        perception.meta.last_update_tick = 18;
        perception.nearest_plant_dist_norm = 0.1;
    }
    brain.tick(eat_context);

    std::size_t eat = 0;
    for (const auto entity : registry.view<BrainComponent>()) {
        const auto* decision = ai_state.decisions.try_get(entity);
        ASSERT_NE(decision, nullptr);
        eat += decision->eat ? 1U : 0U;
    }
    EXPECT_GT(eat, kFounderCount * 0.60)
        << "eat=" << eat << " of " << kFounderCount;
}

TEST(RuntimeContracts, VisionReportsPreviousTickReadyMatesToAffinityBrains) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    world.initialize_spatial_indexes(8.0, 1, 1, 8.0);
    world.set_forage_radius(128.0);

    constexpr std::size_t kPairCount = 60;
    std::vector<entt::entity> seekers;
    seekers.reserve(kPairCount);
    for (std::uint64_t pair = 0; pair < kPairCount; ++pair) {
        const auto genome_id = storage.create_random(5'000'000U + pair);
        const entt::entity seeker = registry.create();
        const auto build = evolution::genetics::PhenotypeBuilder::build(
            genome_id, registry, seeker, storage, &world);
        ASSERT_TRUE(build.ok) << build.msg;
        const double x = static_cast<double>(pair) * 300.0;
        registry.get<TransformComponent>(seeker).position = Vec3{x, 0.0, 0.0};
        registry.get<HeadingComponent>(seeker).forward = Vec3{1.0, 0.0, 0.0};
        registry.get<BrainComponent>(seeker).update_interval = 0.0;
        registry.emplace_or_replace<ReproductionReadinessComponent>(
            seeker,
            ReproductionReadinessComponent{
                .evaluation_tick = 16,
                .lifecycle_allowed = true,
                .density_allowed = true,
                .timer_ready = true,
                .energy_ready = true,
                .feeding_ready = true,
                .mate_signal_ready = true,
                .ready = true,
            });
        seekers.push_back(seeker);

        const entt::entity mate = registry.create();
        registry.emplace<TransformComponent>(
            mate, TransformComponent{.position = Vec3{x, 0.0, 4.0}});
        registry.emplace<MetabolismComponent>(
            mate, MetabolismComponent{.energy = 100.0, .max_energy = 100.0});
        registry.emplace<DietComponent>(mate, DietComponent{DietType::Herbivore});
        registry.emplace<ReproductionReadinessComponent>(
            mate,
            ReproductionReadinessComponent{
                .evaluation_tick = 16,
                .lifecycle_allowed = true,
                .density_allowed = true,
                .timer_ready = true,
                .energy_ready = true,
                .feeding_ready = true,
                .mate_signal_ready = true,
                .ready = true,
            });
    }

    refresh_derived_state(registry, &world);
    RuntimeAiState ai_state;
    SimulationContext context(
        registry, 1.0 / 60.0, 17.0 / 60.0, 17,
        FramePhase::Decide, nullptr, &world, &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();

    VisionSystem vision;
    vision.tick(context);
    BrainInferenceSystem brain(
        storage,
        BrainInferenceSystem::Timing{
            .interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain.tick(context);

    for (const auto seeker : seekers) {
        const auto* perception = ai_state.perception.try_get(seeker);
        const auto* decision = ai_state.decisions.try_get(seeker);
        ASSERT_NE(perception, nullptr);
        ASSERT_NE(decision, nullptr);
        EXPECT_LT(perception->nearest_ready_mate_dist_norm, 1.0);
        EXPECT_TRUE(decision->valid);
    }
}

TEST(RuntimeContracts, SoilVolumeSampleReflectsNutrientChanges) {
    SoilVolumeConfig config{};
    config.width = 8;
    config.height = 4;
    config.depth = 8;
    config.voxel_size = 1.0;
    SoilVolume volume(config);
    volume.at(2, 0, 3).nitrogen = 4.0F;
    const Vec3 position{2.0, 0.0, 3.0};
    EXPECT_FLOAT_EQ(volume.sample(position).nitrogen, 4.0F);
    volume.at(2, 0, 3).nitrogen -= 1.5F;
    EXPECT_FLOAT_EQ(volume.sample(position).nitrogen, 2.5F);
}

TEST(RuntimeContracts, SoilVolumeParallelDiffuseMatchesSerial) {
    SoilVolumeConfig config{};
    config.width = 256;
    config.height = 16;
    config.depth = 256;
    config.voxel_size = 1.0;
    config.diffusion_rate = 0.12F;
    SoilVolume serial(config);
    SoilVolume parallel(config);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                const float value = 1.0F + static_cast<float>((x * 3 + y * 5 + z * 7) % 31) * 0.125F;
                serial.at(x, y, z).nitrogen = value;
                parallel.at(x, y, z).nitrogen = value;
            }
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    serial.diffuse(0.1);
    parallel.diffuse(0.1, jobs);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                EXPECT_FLOAT_EQ(parallel.at(x, y, z).nitrogen, serial.at(x, y, z).nitrogen);
            }
        }
    }
}

TEST(RuntimeContracts, SoilVolumeSurfaceDiffusionConservesNutrients) {
    SoilVolumeConfig config{};
    config.width = 7;
    config.height = 1;
    config.depth = 5;
    config.voxel_size = 1.0;
    config.diffusion_rate = 0.2F;
    config.baseline_nutrient = 0.0F;
    SoilVolume soil(config);
    soil.at(3, 0, 2).nitrogen = 8.0F;

    const double before = soil.mean_nitrogen() * config.width * config.depth;
    soil.diffuse(0.25);
    const double after = soil.mean_nitrogen() * config.width * config.depth;

    EXPECT_LT(soil.at(3, 0, 2).nitrogen, 8.0F);
    EXPECT_GT(soil.at(2, 0, 2).nitrogen, 0.0F);
    EXPECT_NEAR(after, before, 1e-6);
}

TEST(RuntimeContracts, SoilVolumeSurfaceDiffusionSettlesFloatRoundoffDeterministically) {
    SoilVolumeConfig config{};
    config.width = 128;
    config.height = 1;
    config.depth = 128;
    config.voxel_size = 1.0;
    config.diffusion_rate = 0.2F;
    config.baseline_nutrient = 0.0F;
    config.max_nutrient = 20.0F;
    SoilVolume serial(config);
    SoilVolume parallel(config);
    for (int z = 0; z < config.depth; ++z) {
        for (int x = 0; x < config.width; ++x) {
            const float value =
                1.0F + static_cast<float>((x * 7 + z * 11) % 37) * 0.125F;
            serial.at(x, 0, z).nitrogen = value;
            parallel.at(x, 0, z).nitrogen = value;
        }
    }

    const double initial_nitrogen = serial.total_nitrogen();
    JobSystem jobs(JobSystemConfig{.worker_count = 4});
    for (int step = 0; step < 30; ++step) {
        serial.diffuse(0.1);
        parallel.diffuse(0.1, jobs);
    }

    EXPECT_NEAR(serial.total_nitrogen(), initial_nitrogen, 1e-6);
    EXPECT_NEAR(parallel.total_nitrogen(), initial_nitrogen, 1e-6);
    for (int z = 0; z < config.depth; ++z) {
        for (int x = 0; x < config.width; ++x) {
            EXPECT_FLOAT_EQ(parallel.at(x, 0, z).nitrogen,
                            serial.at(x, 0, z).nitrogen);
        }
    }
}

TEST(RuntimeContracts, SoilVolumeRegenerationRestoresConfiguredBaselineWithoutSaturating) {
    SoilVolumeConfig config{};
    config.width = 3;
    config.height = 1;
    config.depth = 3;
    config.baseline_nutrient = 2.0F;
    config.max_nutrient = 3.0F;
    config.regeneration_rate = 0.5F;
    SoilVolume soil(config);

    EXPECT_DOUBLE_EQ(soil.mean_nitrogen(), 2.0);
    soil.at(1, 0, 1).nitrogen = 0.0F;
    soil.regenerate(100.0, nullptr, 1.0);
    EXPECT_FLOAT_EQ(soil.at(1, 0, 1).nitrogen, 2.0F);
    EXPECT_DOUBLE_EQ(soil.mean_nitrogen(), 2.0);
}

TEST(RuntimeContracts, SoilVolumeParallelRegenerateMatchesSerial) {
    SoilVolumeConfig config{};
    config.width = 9;
    config.height = 5;
    config.depth = 7;
    config.voxel_size = 1.0;
    SoilVolume serial(config);
    SoilVolume parallel(config);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                const float value = static_cast<float>((x * 3 + y * 5 + z * 7) % 11) * 0.25F;
                serial.at(x, y, z).nitrogen = value;
                parallel.at(x, y, z).nitrogen = value;
            }
        }
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 3});
    serial.regenerate(0.25, nullptr, 1.0);
    parallel.regenerate(0.25, nullptr, 1.0, jobs);

    for (int y = 0; y < config.height; ++y) {
        for (int z = 0; z < config.depth; ++z) {
            for (int x = 0; x < config.width; ++x) {
                EXPECT_FLOAT_EQ(parallel.at(x, y, z).nitrogen, serial.at(x, y, z).nitrogen);
            }
        }
    }
}

TEST(RuntimeContracts, ParallelPlantGrowthCannotOversubscribeSharedSoilCell) {
    entt::registry registry;
    SimulationWorld world{registry};
    auto soil = std::make_unique<SoilVolume>(SoilVolumeConfig{
        .width = 1, .height = 1, .depth = 1, .voxel_size = 4.0, .baseline_nutrient = 0.0F});
    soil->at(0, 0, 0).nitrogen = 1.0F;
    world.set_soil_volume(std::move(soil));

    constexpr std::size_t kPlantCount = 4096;
    for (std::size_t i = 0; i < kPlantCount; ++i) {
        const entt::entity entity = registry.create();
        registry.emplace<TransformComponent>(entity,
                                             TransformComponent{.position = Vec3{0.0, 0.0, 0.0}});
        registry.emplace<PlantComponent>(
            entity,
            PlantComponent{.energy = 0.0,
                           .max_energy = 10.0,
                           .growth_rate = 10.0,
                           .alive = true});
    }

    JobSystem jobs(JobSystemConfig{.worker_count = 2});
    PlantGrowthSystem growth(1.0);
    SimulationContext context(registry, 1.0, 0.0, 0,
                              FramePhase::WorldUpdate, nullptr, &world, nullptr, &jobs);
    growth.tick(context);

    double total_plant_energy = 0.0;
    for (const auto entity : registry.view<PlantComponent>()) {
        total_plant_energy += registry.get<PlantComponent>(entity).energy;
    }
    constexpr double nitrogen_per_energy = 0.02;
    EXPECT_NEAR(total_plant_energy * nitrogen_per_energy, 1.0, 1e-6);
    ASSERT_NE(world.soil_volume(), nullptr);
    EXPECT_NEAR(world.soil_volume()->at(0, 0, 0).nitrogen, 0.0, 1e-6);
}

TEST(RuntimeContracts, PlantSpatialIndexFindsNearbyPlant) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();

    const entt::entity plant = fixture.spawn_plant(Vec3{10.0, 0.0, 10.0}, 0, 10.0);
    refresh_derived_state(registry, &fixture.app().world());
    auto* index = fixture.app().world().plant_spatial_index();
    ASSERT_NE(index, nullptr);

    std::vector<entt::entity> near;
    index->for_each_in_radius(registry, Vec3{10.0, 0.0, 10.0}, 2.0,
                              [&](entt::entity entity, double) { near.push_back(entity); });
    EXPECT_NE(std::find(near.begin(), near.end(), plant), near.end());

    index->for_each_in_radius(registry, Vec3{100.0, 0.0, 100.0}, 2.0,
                              [](entt::entity, double) { ADD_FAILURE() << "unexpected distant plant"; });
}

TEST(RuntimeContracts, BrainInferenceStaggeringKeepsCachedDecisionAndAgesIt) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();

    const auto genome_id = fixture.create_test_genome(424242);
    const entt::entity creature = fixture.spawn_herbivore(Vec3{0.0, 0.0, 0.0}, genome_id);

    RuntimeAiState ai_state;
    constexpr std::uint32_t kInterval = 3;
    constexpr std::uint32_t kSalt = 0xB0A17U;
    const std::size_t due_tick =
        TemporalBucketer::bucket_for_entity(creature, registry.try_get<GenomeHandleComponent>(creature), kInterval, kSalt);
    const std::size_t skipped_tick = due_tick + 1;

    BrainInferenceSystem system(fixture.storage(),
                                BrainInferenceSystem::Timing{
                                    .interval_ticks = kInterval,
                                    .bucket_salt = kSalt,
                                    .max_perception_age_s = 0.25,
                                });

    SimulationContext due_context(registry,
                                  1.0 / 60.0,
                                  static_cast<double>(due_tick) / 60.0,
                                  due_tick,
                                  FramePhase::Decide,
                                  nullptr,
                                  &world,
                                  &ai_state);
    due_context.prepare_caches();
    due_context.begin_ai_tick();
    system.tick(due_context);

    const auto* fresh = ai_state.decisions.try_get(creature);
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(fresh->valid);
    EXPECT_TRUE(fresh->fresh_this_tick);
    EXPECT_EQ(fresh->last_update_tick, due_tick);
    EXPECT_DOUBLE_EQ(fresh->age_s, 0.0);

    SimulationContext skipped_context(registry,
                                      1.0 / 60.0,
                                      static_cast<double>(skipped_tick) / 60.0,
                                      skipped_tick,
                                      FramePhase::Decide,
                                      nullptr,
                                      &world,
                                      &ai_state);
    skipped_context.prepare_caches();
    skipped_context.begin_ai_tick();
    system.tick(skipped_context);

    const auto* cached = ai_state.decisions.try_get(creature);
    ASSERT_NE(cached, nullptr);
    EXPECT_TRUE(cached->valid);
    EXPECT_FALSE(cached->fresh_this_tick);
    EXPECT_EQ(cached->last_update_tick, due_tick);
    EXPECT_NEAR(cached->age_s, 1.0 / 60.0, 1e-12);
}

TEST(RuntimeContracts, SatiatedFounderCohortWithoutResourceOrMateCuesDoesNotContinuouslyDrive) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    constexpr std::size_t kFounderCount = 120;
    for (std::uint64_t seed = 1; seed <= kFounderCount; ++seed) {
        const auto genome_id = storage.create_random(6'000'000U + seed);
        const entt::entity entity = registry.create();
        const auto build = evolution::genetics::PhenotypeBuilder::build(
            genome_id, registry, entity, storage, &world);
        ASSERT_TRUE(build.ok) << build.msg;
        auto& metabolism = registry.get<MetabolismComponent>(entity);
        metabolism.energy = metabolism.max_energy * 0.70;
        registry.get<BrainComponent>(entity).update_interval = 0.0;
    }

    RuntimeAiState ai_state;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::Decide,
        nullptr, &world, &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    for (const entt::entity entity : registry.view<BrainComponent>()) {
        auto& perception = ai_state.perception.get_or_create(entity);
        perception.meta.valid = true;
        perception.meta.fresh_this_tick = true;
        perception.meta.last_update_tick = 0;
    }

    BrainInferenceSystem brain(
        storage,
        BrainInferenceSystem::Timing{
            .interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain.tick(context);

    double desired_speed_sum = 0.0;
    double throttle_sum = 0.0;
    std::size_t high_drive = 0;
    std::size_t eat = 0;
    std::size_t jump = 0;
    std::size_t attack = 0;
    for (const entt::entity entity : registry.view<BrainComponent>()) {
        const auto* decision = ai_state.decisions.try_get(entity);
        ASSERT_NE(decision, nullptr);
        desired_speed_sum += decision->desired_speed;
        throttle_sum += decision->throttle;
        high_drive += decision->desired_speed >= 0.80 ? 1U : 0U;
        eat += decision->eat ? 1U : 0U;
        jump += decision->jump ? 1U : 0U;
        attack += decision->attack ? 1U : 0U;
    }

    const double mean_desired_speed = desired_speed_sum / kFounderCount;
    const double mean_throttle = throttle_sum / kFounderCount;
    EXPECT_LT(mean_desired_speed, 0.65) << "mean desired speed=" << mean_desired_speed;
    EXPECT_LT(mean_throttle, 0.5) << "mean throttle=" << mean_throttle;
    EXPECT_LT(high_drive, kFounderCount / 2) << "high drive=" << high_drive;
    EXPECT_LT(eat, kFounderCount * 0.30) << "eat=" << eat;
    EXPECT_LT(jump, kFounderCount * 0.20) << "jump=" << jump;
    EXPECT_LT(attack, kFounderCount * 0.20) << "attack=" << attack;
}

TEST(RuntimeContracts, FounderThrustRespondsToHungerWithoutRuntimeOverride) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    constexpr std::size_t kPairCount = 80;
    std::vector<entt::entity> satiated;
    std::vector<entt::entity> hungry;
    satiated.reserve(kPairCount);
    hungry.reserve(kPairCount);
    for (std::uint64_t seed = 1; seed <= kPairCount; ++seed) {
        const auto genome_id = storage.create_random(7'000'000U + seed);
        for (const double energy_fraction : {0.90, 0.35}) {
            const entt::entity entity = registry.create();
            const auto build = evolution::genetics::PhenotypeBuilder::build(
                genome_id, registry, entity, storage, &world);
            ASSERT_TRUE(build.ok) << build.msg;
            registry.emplace_or_replace<DietComponent>(
                entity, DietComponent{DietType::Herbivore});
            registry.get<HeadingComponent>(entity).forward = Vec3{1.0, 0.0, 0.0};
            auto& metabolism = registry.get<MetabolismComponent>(entity);
            metabolism.energy = metabolism.max_energy * energy_fraction;
            registry.get<BrainComponent>(entity).update_interval = 0.0;
            (energy_fraction > 0.5 ? satiated : hungry).push_back(entity);
        }
    }

    RuntimeAiState ai_state;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::Decide,
        nullptr, &world, &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    for (const entt::entity entity : registry.view<BrainComponent>()) {
        auto& perception = ai_state.perception.get_or_create(entity);
        perception.meta.valid = true;
        perception.meta.fresh_this_tick = true;
        perception.meta.last_update_tick = 0;
        perception.nearest_plant_dist_norm = 0.1;
    }

    BrainInferenceSystem brain(
        storage,
        BrainInferenceSystem::Timing{
            .interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    brain.tick(context);

    const auto summarize = [&](const std::vector<entt::entity>& cohort) {
        std::array<double, 3> result{};
        for (const entt::entity entity : cohort) {
            const auto* decision = ai_state.decisions.try_get(entity);
            EXPECT_NE(decision, nullptr);
            if (decision == nullptr) {
                continue;
            }
            result[0] += decision->desired_speed;
            result[1] += decision->impulse_x > 0.0 ? 1.0 : 0.0;
            result[2] += decision->eat ? 1.0 : 0.0;
        }
        for (double& value : result) {
            value /= static_cast<double>(cohort.size());
        }
        return result;
    };
    const auto satiated_summary = summarize(satiated);
    const auto hungry_summary = summarize(hungry);

    // Hunger affects thrust weakly in founders. Mouth reach, not hunger, drives eating.
    EXPECT_GT(hungry_summary[0], satiated_summary[0]);
    EXPECT_GT(hungry_summary[1], 0.70);
    EXPECT_GT(satiated_summary[2], 0.60);
    EXPECT_GT(hungry_summary[2], 0.60);
}

TEST(RuntimeContracts, ScaffoldOffKeepsConfiguredFoodSensorsVisibleToBrain) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->enable_food_payoff_sensors = true;
    world.set_evolution_tuning(std::move(tuning));

    const auto genome_id = create_reachable_food_eat_genome(fixture.storage());
    const entt::entity creature = fixture.spawn_herbivore(Vec3{0.0, 0.0, 0.0}, genome_id);
    auto& metabolism = registry.get<MetabolismComponent>(creature);
    metabolism.energy = metabolism.max_energy * 0.50;
    registry.get<HeadingComponent>(creature).forward = Vec3{1.0, 0.0, 0.0};
    [[maybe_unused]] const entt::entity plant = fixture.spawn_plant(Vec3{0.6, 0.0, 0.0}, 0, 10.0);

    RuntimeAiState ai_state;
    SimulationContext refresh_context(registry,
                                      1.0 / 60.0,
                                      0.0,
                                      0,
                                      FramePhase::RefreshDerivedState,
                                      nullptr,
                                      &world,
                                      &ai_state);
    refresh_context.prepare_caches();
    refresh_derived_state(registry, &world);
    VisionSystem vision;
    vision.tick(refresh_context);
    const auto* perception = ai_state.perception.try_get(creature);
    ASSERT_NE(perception, nullptr);
    ASSERT_GT(perception->reachable_food_confidence, 0.0);

    BrainInferenceSystem system(
        fixture.storage(),
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});

    SimulationContext decide_context(registry,
                                     1.0 / 60.0,
                                     0.0,
                                     0,
                                     FramePhase::Decide,
                                     nullptr,
                                     &world,
                                     &ai_state);
    decide_context.prepare_caches();
    decide_context.begin_ai_tick();
    system.tick(decide_context);

    const auto* decision = ai_state.decisions.try_get(creature);
    ASSERT_NE(decision, nullptr);
    EXPECT_TRUE(decision->valid);
    EXPECT_TRUE(decision->eat);
    EXPECT_EQ(decision->eat_source, ActionSource::Brain);
}

TEST(RuntimeContracts, BrainAttributedOffspringFirstFeedWorksWithScaffoldOff) {
    RuntimeContractsFixture fixture;
    fixture.Initialize();
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->enable_food_payoff_sensors = true;
    world.set_evolution_tuning(std::move(tuning));

    const auto genome_id = create_reachable_food_eat_genome(fixture.storage());
    const entt::entity child = fixture.spawn_herbivore(Vec3{0.0, 0.0, 0.0}, genome_id);
    registry.emplace_or_replace<LineageComponent>(
        child,
        LineageComponent{
            .lineage_id = 2,
            .founder_lineage = 1,
            .parent_lineage_a = 1,
            .genome_id = genome_id,
            .parent_genome_a = genome_id,
            .founder_genome = genome_id,
            .generation = 1,
            .birth_time = 0.0,
            .asexual = true,
        });
    auto& life_history = registry.get_or_emplace<PatchLifeHistoryComponent>(child);
    life_history.birth_patch_id = 7;

    auto& metabolism = registry.get<MetabolismComponent>(child);
    metabolism.energy = metabolism.max_energy * 0.50;
    auto& intent = registry.get<FeedingIntent>(child);
    intent.request_eat = true;
    intent.reach = 1.5;
    intent.rate = 20.0;
    registry.get<HeadingComponent>(child).forward = Vec3{1.0, 0.0, 0.0};
    [[maybe_unused]] const entt::entity plant = fixture.spawn_plant(Vec3{0.3, 0.0, 0.0}, 0, 10.0);

    RuntimeAiState ai_state;
    SimulationContext context(registry,
                              1.0 / 60.0,
                              0.0,
                              0,
                              FramePhase::RefreshDerivedState,
                              nullptr,
                              &world,
                              &ai_state);
    context.prepare_caches();
    context.begin_ai_tick();
    refresh_derived_state(registry, &world);
    VisionSystem vision;
    vision.tick(context);

    BrainInferenceSystem brain(
        fixture.storage(),
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 7, .max_perception_age_s = 0.25});
    context.set_phase(FramePhase::Decide);
    brain.tick(context);
    const auto* decision = ai_state.decisions.try_get(child);
    ASSERT_NE(decision, nullptr);
    ASSERT_TRUE(decision->valid);
    ASSERT_TRUE(decision->eat);
    ASSERT_EQ(decision->eat_source, ActionSource::Brain);

    FeedingSystem feeding;
    context.set_phase(FramePhase::ResolveEcology);
    feeding.tick(context);

    const auto& updated_life_history = registry.get<PatchLifeHistoryComponent>(child);
    EXPECT_TRUE(updated_life_history.first_feed_recorded);
    EXPECT_EQ(updated_life_history.first_feed_eat_source, ActionSource::Brain);
    EXPECT_GT(updated_life_history.first_feed_energy_gain, 0.0);
    const auto& experience = registry.get<FeedingExperienceComponent>(child);
    EXPECT_GT(experience.successful_feeds, 0U);
    EXPECT_EQ(experience.brain_attributed_successful_feeds,
              experience.successful_feeds);
}
