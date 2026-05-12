#include <cmath>
#include <memory>

#include <gtest/gtest.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/brain_inference_system.h"
#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

namespace {

EcologicalMemoryConfig test_config() {
    EcologicalMemoryConfig config{};
    config.enabled = true;
    config.width_cells = 8;
    config.height_cells = 8;
    config.cell_size = 1.0;
    config.half_life_s.fill(10.0);
    config.diffusion.fill(0.0);
    config.max_value.fill(4.0);
    config.telemetry_interval_ticks = 1;
    return config;
}

}  // namespace

TEST(EcologicalMemoryField, DepositsClampAndSampleByWorldPosition) {
    EcologicalMemoryField field(test_config());
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{2.2, 0.0, 3.8}, 1.5);
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{2.2, 0.0, 3.8}, 10.0);

    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Traffic, Vec3{2.1, 0.0, 3.1}), 4.0);
    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Grazing, Vec3{2.1, 0.0, 3.1}), 0.0);
}

TEST(EcologicalMemoryField, IgnoresNonFiniteAndOutOfBoundsDeposits) {
    EcologicalMemoryField field(test_config());
    field.deposit(EcologicalMemoryTrace::Danger, Vec3{std::nan(""), 0.0, 1.0}, 2.0);
    field.deposit(EcologicalMemoryTrace::Danger, Vec3{-1.0, 0.0, 1.0}, 2.0);

    const auto telemetry = field.summarize_and_reset_interval(0.0);
    const auto& danger = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::Danger)];
    EXPECT_DOUBLE_EQ(danger.max, 0.0);
    EXPECT_EQ(danger.active_cells, 0U);
}

TEST(EcologicalMemoryField, DecaysByHalfLifeDeterministically) {
    auto config = test_config();
    config.half_life_s[static_cast<std::size_t>(EcologicalMemoryTrace::Grazing)] = 2.0;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::Grazing, Vec3{1.0, 0.0, 1.0}, 4.0);
    field.update(2.0);

    EXPECT_NEAR(field.sample(EcologicalMemoryTrace::Grazing, Vec3{1.0, 0.0, 1.0}), 2.0, 1e-5);
}

TEST(EcologicalMemoryField, DiffusionStaysFiniteAndIndependent) {
    auto config = test_config();
    config.diffusion[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)] = 0.20;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::CorpseNutrients, Vec3{4.0, 0.0, 4.0}, 4.0);
    field.update(0.1);

    const auto telemetry = field.summarize_and_reset_interval(0.0);
    const auto& corpse = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)];
    const auto& traffic = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::Traffic)];
    EXPECT_TRUE(std::isfinite(corpse.max));
    EXPECT_LE(corpse.max, 4.0);
    EXPECT_GT(corpse.active_cells, 1U);
    EXPECT_DOUBLE_EQ(traffic.max, 0.0);
}

TEST(EcologicalMemorySystems, MovementAndDeathDepositTrafficAndCorpseNutrients) {
    entt::registry registry;
    SimulationWorld world(registry);
    world.set_ecological_memory(std::make_unique<EcologicalMemoryField>(test_config()));
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);

    const auto creature = registry.create();
    registry.emplace<TransformComponent>(creature, TransformComponent{Vec3{2.0, 0.0, 2.0}});
    registry.emplace<KinematicsComponent>(creature).linear_velocity = Vec3{3.0, 0.0, 0.0};
    registry.emplace<MetabolismComponent>(creature).energy = 0.0;
    registry.get<MetabolismComponent>(creature).max_energy = 10.0;

    MotorSystem motor;
    motor.tick(context);
    EXPECT_GT(world.ecological_memory()->sample(EcologicalMemoryTrace::Traffic, Vec3{2.0, 0.0, 2.0}), 0.0);

    MetabolismSystem metabolism;
    metabolism.tick(context);
    EXPECT_GT(world.ecological_memory()->sample(EcologicalMemoryTrace::CorpseNutrients, Vec3{2.0, 0.0, 2.0}), 0.0);
}

TEST(EcologicalMemorySystems, PerceptionReceivesMemoryFeatures) {
    entt::registry registry;
    SimulationWorld world(registry);
    world.set_ecological_memory(std::make_unique<EcologicalMemoryField>(test_config()));
    world.ecological_memory()->deposit(EcologicalMemoryTrace::Danger, Vec3{2.0, 0.0, 2.0}, 1.0);
    world.ecological_memory()->deposit(EcologicalMemoryTrace::Danger, Vec3{3.0, 0.0, 2.0}, 3.0);
    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);

    const auto creature = registry.create();
    registry.emplace<TransformComponent>(creature, TransformComponent{Vec3{2.0, 0.0, 2.0}});
    registry.emplace<VisionComponent>(creature);
    registry.emplace<HeadingComponent>(creature).forward = Vec3{1.0, 0.0, 0.0};

    VisionSystem vision;
    vision.tick(context);
    const auto* snap = context.perception().try_get(creature);
    ASSERT_NE(snap, nullptr);
    EXPECT_GT(snap->memory_local_danger, 0.0);
    EXPECT_LT(snap->memory_nearest_danger_dist_norm, 1.0);
}

TEST(EcologicalMemorySystems, BehaviorInfluenceSteersAwayFromDanger) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    auto config = test_config();
    config.behavior_influence = 1.0;
    auto memory = std::make_unique<EcologicalMemoryField>(config);
    memory->deposit(EcologicalMemoryTrace::Danger, Vec3{2.0, 0.0, 3.0}, 4.0);
    world.set_ecological_memory(std::move(memory));

    const auto genome_id = storage.create_random(1234);
    const auto creature = registry.create();
    registry.emplace<TransformComponent>(creature, TransformComponent{Vec3{2.0, 0.0, 2.0}});
    registry.emplace<KinematicsComponent>(creature);
    auto& metabolism = registry.emplace<MetabolismComponent>(creature);
    metabolism.energy = 20.0;
    metabolism.max_energy = 100.0;
    registry.emplace<LifecycleComponent>(creature);
    registry.emplace<GenomeHandleComponent>(creature, GenomeHandleComponent{genome_id});
    auto& brain = registry.emplace<BrainComponent>(creature);
    brain.output_count = 0;
    brain.update_interval = 0.0;
    registry.emplace<VisionComponent>(creature);
    registry.emplace<HeadingComponent>(creature).forward = Vec3{1.0, 0.0, 0.0};
    registry.emplace<DietComponent>(creature, DietComponent{.type = DietType::Herbivore});

    SimulationContext context(registry, 0.1, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    VisionSystem vision;
    vision.tick(context);

    BrainInferenceSystem brain_system(storage, false);
    brain_system.tick(context);

    const auto* decision = context.decisions().try_get(creature);
    ASSERT_NE(decision, nullptr);
    EXPECT_TRUE(decision->valid);
    EXPECT_LT(decision->impulse_z, -0.1);
}

TEST(EcologicalMemorySystems, PlantGrowthBoostedAndSuppressedWithinBounds) {
    entt::registry registry;
    SimulationWorld world(registry);
    auto memory = std::make_unique<EcologicalMemoryField>(test_config());
    memory->deposit(EcologicalMemoryTrace::CorpseNutrients, Vec3{1.0, 0.0, 1.0}, 4.0);
    memory->deposit(EcologicalMemoryTrace::Grazing, Vec3{3.0, 0.0, 1.0}, 4.0);
    world.set_ecological_memory(std::move(memory));
    SoilConfig soil_config{};
    soil_config.width_cells = 8;
    soil_config.height_cells = 8;
    soil_config.cell_size = 1.0;
    auto soil = std::make_unique<SoilGrid>(soil_config);
    for (int z = 0; z < soil->height(); ++z) {
        for (int x = 0; x < soil->width(); ++x) {
            soil->at(x, z) = 10.0F;
        }
    }
    world.set_soil_grid(std::move(soil));

    const auto boosted = registry.create();
    registry.emplace<TransformComponent>(boosted, TransformComponent{Vec3{1.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(boosted).energy = 1.0;
    const auto suppressed = registry.create();
    registry.emplace<TransformComponent>(suppressed, TransformComponent{Vec3{3.0, 0.0, 1.0}});
    registry.emplace<PlantComponent>(suppressed).energy = 1.0;

    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::WorldUpdate, nullptr, &world);
    PlantGrowthSystem growth(1.0);
    growth.tick(context);

    EXPECT_GT(registry.get<PlantComponent>(boosted).energy, registry.get<PlantComponent>(suppressed).energy);
    EXPECT_LE(registry.get<PlantComponent>(boosted).energy, registry.get<PlantComponent>(boosted).max_energy);
}

TEST(EcologicalMemorySystems, ToxicPlantFeedingDepositsDanger) {
    entt::registry registry;
    SimulationWorld world(registry);
    EnvironmentConfig env{};
    env.terrain.width_cells = 32;
    env.terrain.height_cells = 32;
    env.terrain.cell_size = 1.0;
    env.soil_mode = SoilMode::Legacy2D;
    env.soil.width_cells = 32;
    env.soil.height_cells = 32;
    env.soil.cell_size = 1.0;
    initialize_environment(registry, world, env);
    world.set_ecological_memory(std::make_unique<EcologicalMemoryField>(test_config()));

    const auto plant_entity = registry.create();
    registry.emplace<TransformComponent>(plant_entity, TransformComponent{Vec3{2.0, 0.0, 2.0}});
    auto& plant = registry.emplace<PlantComponent>(plant_entity);
    plant.species_id = 6;
    plant.patch_id = 42;
    plant.energy = 10.0;
    plant.max_energy = 20.0;
    plant.radius = 1.0;

    const auto creature = registry.create();
    registry.emplace<TransformComponent>(creature, TransformComponent{Vec3{2.2, 0.0, 2.0}});
    auto& metabolism = registry.emplace<MetabolismComponent>(creature);
    metabolism.energy = 10.0;
    metabolism.max_energy = 100.0;
    registry.emplace<FeedingIntent>(creature, FeedingIntent{.request_eat = true, .reach = 2.0, .rate = 8.0});
    registry.emplace<DietComponent>(creature, DietComponent{.type = DietType::Herbivore});
    registry.emplace<HerbivoreTag>(creature);
    registry.emplace<EcologicalTraitComponent>(creature);
    registry.emplace<HealthComponent>(creature);
    registry.emplace<PatchMemoryComponent>(creature);

    SimulationContext refresh_context(registry, 1.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    DerivedStateRefreshSystem refresh;
    refresh.tick(refresh_context);

    SimulationContext feed_context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &world);
    FeedingSystem feeding;
    feeding.tick(feed_context);

    EXPECT_GT(world.ecological_memory()->sample(EcologicalMemoryTrace::Grazing, Vec3{2.0, 0.0, 2.0}), 0.0);
    EXPECT_GT(world.ecological_memory()->sample(EcologicalMemoryTrace::Danger, Vec3{2.0, 0.0, 2.0}), 0.0);
    const auto& patch_memory = registry.get<PatchMemoryComponent>(creature);
    EXPECT_EQ(patch_memory.current_patch_id, 42U);
    EXPECT_EQ(patch_memory.slots[0].patch_id, 42U);
    EXPECT_GT(patch_memory.slots[0].visit_count, 0U);
    EXPECT_GT(patch_memory.slots[0].last_feed_rate, 0.0);
}

TEST(EcologicalMemorySystems, ForagingScaffoldModesSeparateHintFromOverride) {
    entt::registry registry;
    evolution::genetics::GenomeStorage storage;
    SimulationWorld world(registry);
    EnvironmentConfig env{};
    env.terrain.width_cells = 32;
    env.terrain.height_cells = 32;
    env.terrain.cell_size = 1.0;
    env.soil_mode = SoilMode::Legacy2D;
    env.soil.width_cells = 32;
    env.soil.height_cells = 32;
    env.soil.cell_size = 1.0;
    initialize_environment(registry, world, env);

    const auto plant_entity = registry.create();
    registry.emplace<TransformComponent>(plant_entity, TransformComponent{Vec3{4.0, 0.0, 2.0}});
    auto& plant = registry.emplace<PlantComponent>(plant_entity);
    plant.energy = 10.0;
    plant.radius = 1.0;

    const auto genome_id = storage.create_random(77);
    const auto creature = registry.create();
    registry.emplace<TransformComponent>(creature, TransformComponent{Vec3{2.0, 0.0, 2.0}});
    registry.emplace<KinematicsComponent>(creature);
    auto& metabolism = registry.emplace<MetabolismComponent>(creature);
    metabolism.energy = 10.0;
    metabolism.max_energy = 100.0;
    registry.emplace<LifecycleComponent>(creature);
    registry.emplace<GenomeHandleComponent>(creature, GenomeHandleComponent{genome_id});
    auto& brain = registry.emplace<BrainComponent>(creature);
    brain.output_count = 0;
    brain.update_interval = 0.0;
    registry.emplace<DietComponent>(creature, DietComponent{.type = DietType::Herbivore});
    registry.emplace<HerbivoreTag>(creature);
    registry.emplace<HeadingComponent>(creature).forward = Vec3{1.0, 0.0, 0.0};
    registry.emplace<BrainRuntimeMemoryComponent>(creature);
    registry.emplace<BrainOptionStateComponent>(creature);
    registry.emplace<PatchMemoryComponent>(creature);

    SimulationContext refresh_context(registry, 0.1, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, &world);
    DerivedStateRefreshSystem refresh;
    refresh.tick(refresh_context);

    SimulationContext off_context(registry, 0.1, 0.0, 0, FramePhase::Decide, nullptr, &world);
    BrainInferenceSystem off_brain(
        storage,
        BrainInferenceSystem::ForagingScaffoldMode::Off,
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 1, .max_perception_age_s = 0.25});
    off_brain.tick(off_context);
    const auto* off_decision = off_context.decisions().try_get(creature);
    ASSERT_NE(off_decision, nullptr);
    EXPECT_TRUE(off_decision->valid);
    EXPECT_FALSE(off_decision->eat);
    EXPECT_NEAR(off_decision->impulse_x, 0.0, 1e-9);
    EXPECT_NEAR(off_decision->impulse_z, 0.0, 1e-9);

    SimulationContext input_context(registry, 0.1, 0.0, 1, FramePhase::Decide, nullptr, &world);
    BrainInferenceSystem input_brain(
        storage,
        BrainInferenceSystem::ForagingScaffoldMode::InputOnly,
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 1, .max_perception_age_s = 0.25});
    input_brain.tick(input_context);
    const auto* input_decision = input_context.decisions().try_get(creature);
    ASSERT_NE(input_decision, nullptr);
    EXPECT_TRUE(input_decision->valid);
    EXPECT_FALSE(input_decision->eat);
    EXPECT_NEAR(input_decision->impulse_x, 0.0, 1e-9);
    EXPECT_NEAR(input_decision->impulse_z, 0.0, 1e-9);

    SimulationContext soft_context(registry, 0.1, 0.0, 2, FramePhase::Decide, nullptr, &world);
    BrainInferenceSystem soft_brain(
        storage,
        BrainInferenceSystem::ForagingScaffoldMode::SoftHint,
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 1, .max_perception_age_s = 0.25});
    soft_brain.tick(soft_context);
    const auto* soft_decision = soft_context.decisions().try_get(creature);
    ASSERT_NE(soft_decision, nullptr);
    EXPECT_TRUE(soft_decision->valid);
    EXPECT_FALSE(soft_decision->eat);
    EXPECT_GT(soft_decision->impulse_x, 0.20);
    const double soft_impulse_x = soft_decision->impulse_x;

    SimulationContext full_context(registry, 0.1, 0.0, 3, FramePhase::Decide, nullptr, &world);
    BrainInferenceSystem full_brain(
        storage,
        BrainInferenceSystem::ForagingScaffoldMode::FullOverride,
        BrainInferenceSystem::Timing{.interval_ticks = 1, .bucket_salt = 1, .max_perception_age_s = 0.25});
    full_brain.tick(full_context);
    const auto* full_decision = full_context.decisions().try_get(creature);
    ASSERT_NE(full_decision, nullptr);
    EXPECT_TRUE(full_decision->valid);
    EXPECT_TRUE(full_decision->eat);
    EXPECT_GT(full_decision->impulse_x, soft_impulse_x);
}

TEST(EcologicalMemorySystems, DisabledMemoryProducesNoInfluence) {
    auto config = test_config();
    config.enabled = false;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{1.0, 0.0, 1.0}, 3.0);

    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Traffic, Vec3{1.0, 0.0, 1.0}), 0.0);
}
