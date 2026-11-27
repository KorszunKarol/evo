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

