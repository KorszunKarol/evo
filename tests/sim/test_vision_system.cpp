#include "evolution/sim/hot/creature_phase_queries.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/reproduction.h"
#include <gtest/gtest.h>

#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_spatial_query.h"
#include "evolution/sim/environment/patch_ecology.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/temporal_bucketer.h"

#include <memory>
#include <cmath>
#include "evolution/sim/state_digest.h"

using namespace evolution::sim;

namespace {

entt::entity make_creature(entt::registry &registry, const Vec3 &pos,
                           bool carnivore) {
  const entt::entity e = registry.create();
  registry.emplace<TransformComponent>(e, TransformComponent{pos});
  registry.emplace<KinematicsComponent>(e, KinematicsComponent{});
  registry.emplace<MetabolismComponent>(e, MetabolismComponent{});
  registry.emplace<VisionComponent>(e,
                                    VisionComponent{.fov_degrees = 120.0,
                                                    .num_rays = 8,
                                                    .max_range = 15.0,
                                                    .eye_height_offset = 0.3});
  registry.emplace<HeadingComponent>(
      e, HeadingComponent{.forward = Vec3{1.0, 0.0, 0.0}});
  registry.emplace<DietComponent>(
      e, DietComponent{carnivore ? DietType::Carnivore : DietType::Herbivore});
  registry.emplace<FeedingIntent>(e, FeedingIntent{.request_eat = true,
                                                   .reach = 1.5,
                                                   .rate = 10.0});
  if (carnivore) {
    registry.emplace<CarnivoreTag>(e);
  } else {
    registry.emplace<HerbivoreTag>(e);
  }
  return e;
}

void refresh_derived_state(entt::registry &registry,
                           SimulationWorld *world = nullptr) {
  DerivedStateRefreshSystem refresh;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, world);
  refresh.tick(context);
}

} // namespace

TEST(VisionSystem, DetectsPlantInFrontRay) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(plant,
                                       TransformComponent{Vec3{4.0, 0.0, 0.0}});
  registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0,
                                                         .max_energy = 20.0,
                                                         .radius = 0.5,
                                                         .alive = true});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  ASSERT_EQ(snap->active_ray_count, 8u);

  bool saw_plant = false;
  for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
    const auto &ray = snap->vision_rays[i];
    if (ray.hit_type == VisionHitType::Plant) {
      saw_plant = true;
      EXPECT_LT(ray.distance_normalized, 1.0);
    }
  }
  EXPECT_TRUE(saw_plant);
}

TEST(VisionSystem, FoodPayoffSensorPointsTowardPositivePlant) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
  EvolutionTuning tuning{};
  tuning.enable_food_payoff_sensors = true;
  world.set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

  const entt::entity empty_front = registry.create();
  registry.emplace<TransformComponent>(
      empty_front, TransformComponent{Vec3{3.0, 0.0, 0.0}});
  registry.emplace<PlantComponent>(empty_front, PlantComponent{.energy = 0.0,
                                                               .max_energy = 20.0,
                                                               .radius = 0.5,
                                                               .alive = true});

  const entt::entity food_left = registry.create();
  registry.emplace<TransformComponent>(
      food_left, TransformComponent{Vec3{0.0, 0.0, 4.0}});
  registry.emplace<PlantComponent>(food_left, PlantComponent{.energy = 20.0,
                                                             .max_energy = 20.0,
                                                             .radius = 0.5,
                                                             .alive = true});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_GT(snap->food_payoff_strength, 0.0);
  EXPECT_GT(snap->positive_food_confidence, 0.0);
  EXPECT_LT(snap->nearest_positive_food_dist_norm, 1.0);
  EXPECT_GT(snap->food_payoff_bearing_rel, 0.2);
  EXPECT_DOUBLE_EQ(snap->reachable_food_confidence, 0.0);
  EXPECT_DOUBLE_EQ(snap->reachable_food_dist_norm, 1.0);
}

TEST(VisionSystem, FoodPayoffSensorReportsReachablePositivePlant) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
  EvolutionTuning tuning{};
  tuning.enable_food_payoff_sensors = true;
  world.set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

  const entt::entity food_front = registry.create();
  registry.emplace<TransformComponent>(
      food_front, TransformComponent{Vec3{1.4, 0.0, 0.0}});
  registry.emplace<PlantComponent>(food_front, PlantComponent{.energy = 20.0,
                                                              .max_energy = 20.0,
                                                              .radius = 0.5,
                                                              .alive = true});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_GT(snap->reachable_food_strength, 0.0);
  EXPECT_GT(snap->reachable_food_confidence, 0.0);
  EXPECT_LT(snap->reachable_food_dist_norm, 0.2);
  EXPECT_NEAR(snap->reachable_food_bearing_rel, 0.0, 0.1);
}

TEST(VisionSystem, DistantFoodCueSamplesDerivedBiomassFieldBeyondVisualRange) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
  world.set_forage_radius(64.0);
  PatchEcologyConfig patch_config{};
  patch_config.enabled = true;
  patch_config.cell_size = 4.0;
  auto patch_grid = std::make_unique<EcoPatchGrid>(patch_config);
  patch_grid->resize_for_world(64.0, 64.0);
  world.set_eco_patch_grid(std::move(patch_grid));
  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(
      plant, TransformComponent{Vec3{30.0, 0.0, 10.0}});
  registry.emplace<PlantComponent>(
      plant, PlantComponent{.energy = 20.0, .max_energy = 20.0, .alive = true});

  refresh_derived_state(registry, &world);
  world.eco_patch_grid()->refresh_plant_aggregates(registry, 64.0);
  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);
  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_LT(snap->distant_food_dist_norm, 1.0);
  EXPECT_GT(snap->distant_food_bearing_rel, 0.0);
  EXPECT_DOUBLE_EQ(snap->nearest_plant_dist_norm, 1.0);
}

TEST(VisionSystem, DistantPlantCueIsNotFoodForCarnivore) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
  world.set_forage_radius(64.0);
  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, true);
  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(
      plant, TransformComponent{Vec3{30.0, 0.0, 10.0}});
  registry.emplace<PlantComponent>(
      plant, PlantComponent{.energy = 20.0, .max_energy = 20.0, .alive = true});

  refresh_derived_state(registry, &world);
  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_DOUBLE_EQ(snap->distant_food_dist_norm, 1.0);
  EXPECT_DOUBLE_EQ(snap->distant_food_bearing_rel, 0.0);
}

TEST(VisionSystem, FoodPayoffSensorCanBeDisabled) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(plant,
                                       TransformComponent{Vec3{4.0, 0.0, 0.0}});
  registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 20.0,
                                                         .max_energy = 20.0,
                                                         .radius = 0.5,
                                                         .alive = true});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_DOUBLE_EQ(snap->food_payoff_strength, 0.0);
  EXPECT_DOUBLE_EQ(snap->positive_food_confidence, 0.0);
  EXPECT_DOUBLE_EQ(snap->nearest_positive_food_dist_norm, 1.0);
  EXPECT_DOUBLE_EQ(snap->reachable_food_strength, 0.0);
  EXPECT_DOUBLE_EQ(snap->reachable_food_confidence, 0.0);
  EXPECT_DOUBLE_EQ(snap->reachable_food_dist_norm, 1.0);
}

TEST(VisionSystem, FovClippingExcludesTargetBehindObserver) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(
      plant, TransformComponent{Vec3{-3.0, 0.0, 0.0}});
  registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0,
                                                         .max_energy = 20.0,
                                                         .radius = 0.5,
                                                         .alive = true});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
    EXPECT_NE(snap->vision_rays[i].hit_type, VisionHitType::Plant);
  }
}

TEST(VisionSystem, ClassifiesCreatureTypes) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
  const entt::entity herb = make_creature(registry, Vec3{5.0, 0.0, 1.0}, false);
  const entt::entity carn = make_creature(registry, Vec3{5.0, 0.0, -1.0}, true);
  (void)herb;
  (void)carn;

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  bool saw_herb = false;
  bool saw_carn = false;
  for (std::size_t i = 0; i < snap->active_ray_count; ++i) {
    saw_herb =
        saw_herb || snap->vision_rays[i].hit_type == VisionHitType::Herbivore;
    saw_carn =
        saw_carn || snap->vision_rays[i].hit_type == VisionHitType::Carnivore;
  }

  EXPECT_TRUE(saw_herb);
  EXPECT_TRUE(saw_carn);
  EXPECT_EQ(snap->active_ray_count, 8u);
}

TEST(VisionSystem, MateCueReportsSignalReadyCreatureBeforeFundingCompletes) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
  const entt::entity candidate =
      make_creature(registry, Vec3{30.0, 0.0, 10.0}, false);
  registry.emplace<ReproductionReadinessComponent>(
      candidate,
      ReproductionReadinessComponent{
          .evaluation_tick = 9,
          .required_energy = 100.0,
          .available_energy = 100.0,
          .lifecycle_allowed = true,
          .density_allowed = true,
          .timer_ready = true,
          .energy_ready = true,
          .feeding_ready = true,
          .mate_signal_ready = true,
          .ready = true});

  refresh_derived_state(registry, &world);
  VisionSystem system;
  SimulationContext ready_context(registry, 1.0 / 60.0, 0.0, 10,
                                  FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(ready_context);

  const auto *ready = ready_context.perception().try_get(observer);
  ASSERT_NE(ready, nullptr);
  EXPECT_LT(ready->nearest_ready_mate_dist_norm, 1.0);
  EXPECT_GT(ready->nearest_ready_mate_bearing_rel, 0.0);

  auto& candidate_readiness =
      registry.get<ReproductionReadinessComponent>(candidate);
  candidate_readiness.energy_ready = false;
  candidate_readiness.ready = false;
  candidate_readiness.evaluation_tick = 10;
  refresh_derived_state(registry, &world);
  SimulationContext funding_context(registry, 1.0 / 60.0, 0.0, 11,
                                    FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(funding_context);
  const auto *funding = funding_context.perception().try_get(observer);
  ASSERT_NE(funding, nullptr);
  EXPECT_LT(funding->nearest_ready_mate_dist_norm, 1.0);

  candidate_readiness.evaluation_tick = 8;
  refresh_derived_state(registry, &world);
  SimulationContext stale_context(registry, 1.0 / 60.0, 0.0, 11,
                                  FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(stale_context);
  const auto *stale = stale_context.perception().try_get(observer);
  ASSERT_NE(stale, nullptr);
  EXPECT_DOUBLE_EQ(stale->nearest_ready_mate_dist_norm, 1.0);

  candidate_readiness.mate_signal_ready = false;
  candidate_readiness.feeding_ready = false;
  candidate_readiness.evaluation_tick = 10;
  refresh_derived_state(registry, &world);
  SimulationContext blocked_context(registry, 1.0 / 60.0, 0.0, 11,
                                    FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(blocked_context);
  const auto *blocked = blocked_context.perception().try_get(observer);
  ASSERT_NE(blocked, nullptr);
  EXPECT_DOUBLE_EQ(blocked->nearest_ready_mate_dist_norm, 1.0);
  EXPECT_DOUBLE_EQ(blocked->nearest_ready_mate_bearing_rel, 0.0);
}

TEST(VisionSystem, MateCuePrioritizesNearestSignalReadyMate) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
  const entt::entity prospective =
      make_creature(registry, Vec3{20.0, 0.0, 10.0}, false);
  const entt::entity funded =
      make_creature(registry, Vec3{40.0, 0.0, -20.0}, false);
  registry.emplace<ReproductionReadinessComponent>(
      prospective,
      ReproductionReadinessComponent{
          .evaluation_tick = 9,
          .required_energy = 100.0,
          .available_energy = 70.0,
          .lifecycle_allowed = true,
          .density_allowed = true,
          .timer_ready = true,
          .energy_ready = false,
          .feeding_ready = true,
          .mate_signal_ready = true,
          .ready = false});
  registry.emplace<ReproductionReadinessComponent>(
      funded,
      ReproductionReadinessComponent{
          .evaluation_tick = 9,
          .required_energy = 100.0,
          .available_energy = 120.0,
          .lifecycle_allowed = true,
          .density_allowed = true,
          .timer_ready = true,
          .energy_ready = true,
          .feeding_ready = true,
          .mate_signal_ready = true,
          .ready = true});

  refresh_derived_state(registry, &world);
  VisionSystem system;
  SimulationContext funded_context(registry, 1.0 / 60.0, 0.0, 10,
                                    FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(funded_context);
  const auto *funded_signal = funded_context.perception().try_get(observer);
  ASSERT_NE(funded_signal, nullptr);
  EXPECT_GT(funded_signal->nearest_ready_mate_bearing_rel, 0.0);

  auto &funded_readiness = registry.get<ReproductionReadinessComponent>(funded);
  funded_readiness.energy_ready = false;
  funded_readiness.ready = false;
  funded_readiness.evaluation_tick = 10;
  registry.get<ReproductionReadinessComponent>(prospective).evaluation_tick = 10;
  refresh_derived_state(registry, &world);
  SimulationContext prospective_context(registry, 1.0 / 60.0, 0.0, 11,
                                         FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(prospective_context);
  const auto *prospective_signal = prospective_context.perception().try_get(observer);
  ASSERT_NE(prospective_signal, nullptr);
  EXPECT_GT(prospective_signal->nearest_ready_mate_bearing_rel, 0.0);
}

TEST(VisionSystem, PursuitBearingIsHeadingRelative) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, true);
  registry.patch<HeadingComponent>(observer, [](auto &heading) {
    heading.forward = Vec3{0.0, 0.0, 1.0};
  });
  const entt::entity target =
      make_creature(registry, Vec3{10.0, 0.0, 0.0}, false);
  registry.emplace<PursuitComponent>(
      observer,
      PursuitComponent{.target_entity = target, .engage_distance = 20.0});

  refresh_derived_state(registry, &world);

  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);

  const auto *snap = context.perception().try_get(observer);
  ASSERT_NE(snap, nullptr);
  EXPECT_EQ(snap->pursuit_target, target);
  // 10 m of a 20 m engage distance.
  EXPECT_NEAR(snap->pursuit_proximity, 0.5, 1e-12);
  EXPECT_NEAR(snap->pursuit_bearing, -0.5, 1e-12);
}

TEST(VisionSystem, PursuitDistancePreservesContractionOrder) {
  entt::registry registry;
  SimulationWorld world{registry};
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
  const auto observer = make_creature(registry, Vec3{}, true);
  const auto target = make_creature(
      registry, Vec3{0x1.108b134a1f085p+1, 0.0, 0x1.9161470d14d50p+1}, false);
  registry.emplace<PursuitComponent>(
      observer, PursuitComponent{.target_entity = target, .engage_distance = 20.0});
  refresh_derived_state(registry, &world);
  VisionSystem system;
  SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world);
  system.tick(context);
  const auto *snapshot = context.perception().try_get(observer);
  ASSERT_NE(snapshot, nullptr);
  // The opposite fused operand order produces the adjacent distance double ...94a.
  EXPECT_EQ(snapshot->pursuit_proximity, 1.0 - 0x1.8421eddb9b949p-3);
}

TEST(VisionSystem, StaggeredCadenceKeepsCachedSnapshotAndAgesIt) {
  entt::registry registry;
  SimulationWorld world{registry};
  RuntimeAiState ai_state;
  world.initialize_spatial_indexes(2.0, 1, 1, 2.0);

  const entt::entity observer =
      make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);

  const entt::entity plant = registry.create();
  registry.emplace<TransformComponent>(plant,
                                       TransformComponent{Vec3{4.0, 0.0, 0.0}});
  registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0,
                                                         .max_energy = 20.0,
                                                         .radius = 0.5,
                                                         .alive = true});

  refresh_derived_state(registry, &world);

  constexpr std::uint32_t kInterval = 2;
  constexpr std::uint32_t kSalt = 0xA11CEU;
  const std::size_t due_tick =
      TemporalBucketer::bucket_for_entity(observer, nullptr, kInterval, kSalt);
  const std::size_t skipped_tick = due_tick + 1;

  VisionSystem system(VisionSystem::Timing{
      .interval_ticks = kInterval,
      .bucket_salt = kSalt,
      .max_snapshot_age_s = 0.25,
  });

  SimulationContext due_context(
      registry, 1.0 / 60.0, static_cast<double>(due_tick) / 60.0, due_tick,
      FramePhase::RefreshDerivedState, nullptr, &world, &ai_state);
  due_context.prepare_caches();
  due_context.begin_ai_tick();
  system.tick(due_context);

  const auto *fresh = ai_state.perception.try_get(observer);
  ASSERT_NE(fresh, nullptr);
  EXPECT_TRUE(fresh->meta.valid);
  EXPECT_TRUE(fresh->meta.fresh_this_tick);
  EXPECT_EQ(fresh->meta.last_update_tick, due_tick);
  EXPECT_DOUBLE_EQ(fresh->meta.age_s, 0.0);
  EXPECT_EQ(fresh->active_ray_count, 8u);

  SimulationContext skipped_context(
      registry, 1.0 / 60.0, static_cast<double>(skipped_tick) / 60.0,
      skipped_tick, FramePhase::RefreshDerivedState, nullptr, &world,
      &ai_state);
  skipped_context.prepare_caches();
  skipped_context.begin_ai_tick();
  system.tick(skipped_context);

  const auto *cached = ai_state.perception.try_get(observer);
  ASSERT_NE(cached, nullptr);
  EXPECT_TRUE(cached->meta.valid);
  EXPECT_FALSE(cached->meta.fresh_this_tick);
  EXPECT_EQ(cached->meta.last_update_tick, due_tick);
  EXPECT_NEAR(cached->meta.age_s, 1.0 / 60.0, 1e-12);
  EXPECT_EQ(cached->active_ray_count, 8u);
}

TEST(VisionSystem, ParallelPathMatchesSerialSnapshot) {
  auto run = [](bool parallel, evolution::sim::JobSystem *jobs) {
    entt::registry registry;
    SimulationWorld world{registry};
    RuntimeAiState ai_state;
    world.initialize_spatial_indexes(2.0, 16, 16, 2.0);

    const entt::entity observer =
        make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
    registry.emplace_or_replace<ContactSenseComponent>(observer,
        ContactSenseComponent{3, Vec3{0.0, 1.0, 0.0}, 100.0});
    registry.emplace_or_replace<ThreatComponent>(observer,
        ThreatComponent{entt::null, Vec3{1.0, 0.0, 0.0}});
    for (int i = 1; i < 6; ++i) {
      make_creature(registry, Vec3{static_cast<double>(i * 2), 0.0, 1.0},
                    i % 2 == 0);
    }
    const entt::entity plant = registry.create();
    registry.emplace<TransformComponent>(
        plant, TransformComponent{Vec3{4.0, 0.0, 0.0}});
    registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0,
                                                           .max_energy = 20.0,
                                                           .radius = 0.5,
                                                           .alive = true});

    refresh_derived_state(registry, &world);

    VisionSystem system(VisionSystem::Timing{
        .interval_ticks = 1,
        .bucket_salt = 0xA11CEU,
        .max_snapshot_age_s = 0.25,
        .parallel_min_entities = parallel ? 1u : 9999u,
        .parallel_grain_size = 1,
    });
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::RefreshDerivedState, nullptr, &world,
                              &ai_state, jobs);
    context.prepare_caches();
    context.begin_ai_tick();
    system.tick(context);
    const auto *snap = ai_state.perception.try_get(observer);
    EXPECT_NE(snap, nullptr);
    return snap != nullptr ? *snap : PerceptionSnapshot{};
  };

  const PerceptionSnapshot serial = run(false, nullptr);
  JobSystem jobs(JobSystemConfig{.worker_count = 2});
  const PerceptionSnapshot parallel = run(true, &jobs);

  EXPECT_GT(jobs.stats().parallel_for_jobs, 0u);
  EXPECT_EQ(parallel.active_ray_count, serial.active_ray_count);
  for (std::size_t i = 0; i < parallel.active_ray_count; ++i) {
    EXPECT_EQ(parallel.vision_rays[i].hit_type, serial.vision_rays[i].hit_type);
    EXPECT_DOUBLE_EQ(parallel.vision_rays[i].distance_normalized,
                     serial.vision_rays[i].distance_normalized);
    EXPECT_DOUBLE_EQ(parallel.vision_rays[i].hit_energy_fraction,
                     serial.vision_rays[i].hit_energy_fraction);
  }
  EXPECT_EQ(parallel.vision_buffer, serial.vision_buffer);
  EXPECT_DOUBLE_EQ(serial.contact_count_norm, 0.5);
  EXPECT_DOUBLE_EQ(parallel.contact_count_norm, serial.contact_count_norm);
  EXPECT_DOUBLE_EQ(parallel.contact_force_norm, 0.5);
  EXPECT_DOUBLE_EQ(parallel.contact_normal_sum.y, 1.0);
  EXPECT_TRUE(serial.threat_present);
  EXPECT_EQ(parallel.threat_present, serial.threat_present);
  EXPECT_DOUBLE_EQ(parallel.threat_direction.x, 1.0);
  EXPECT_DOUBLE_EQ(parallel.nearest_plant_dist_norm,
                   serial.nearest_plant_dist_norm);
  EXPECT_DOUBLE_EQ(parallel.nearest_prey_dist_norm,
                   serial.nearest_prey_dist_norm);
  EXPECT_DOUBLE_EQ(parallel.local_competition_pressure,
                   serial.local_competition_pressure);
}

TEST(PlantFrameTable, ExactQueryRowsOwnStateUntilRebuild) {
  entt::registry registry;
  const auto plant = registry.create();
  const double exact_position = std::nextafter(4.0, 5.0);
  const double exact_energy = std::nextafter(10.0, 11.0);
  const double exact_radius = std::nextafter(0.5, 1.0);
  registry.emplace<TransformComponent>(plant,
      TransformComponent{Vec3{exact_position, 2.0, 3.0}});
  registry.emplace<PlantComponent>(plant,
      PlantComponent{.species_id = 2, .energy = exact_energy,
                     .max_energy = 20.0, .radius = exact_radius, .alive = true});
  PlantFrameTable table;
  rebuild_plant_frame_table(registry, table);
  ASSERT_EQ(table.size(), 1U);
  ASSERT_EQ(table.query_position.size(), table.size());
  ASSERT_EQ(table.query_state.size(), table.size());
  EXPECT_EQ(table.query_position[0].x, exact_position);
  EXPECT_EQ(table.query_state[0].energy, exact_energy);
  EXPECT_EQ(table.query_state[0].radius, exact_radius);
  EXPECT_EQ(table.query_state[0].species_id, 2U);
  EXPECT_TRUE(table.query_state[0].alive);
  registry.get<PlantComponent>(plant).energy = 0.0;
  registry.get<PlantComponent>(plant).alive = false;
  EXPECT_EQ(table.query_state[0].energy, exact_energy);
  EXPECT_TRUE(table.query_state[0].alive);
  rebuild_plant_frame_table(registry, table);
  EXPECT_EQ(table.query_state[0].energy, 0.0);
  EXPECT_FALSE(table.query_state[0].alive);
  registry.destroy(plant);
  rebuild_plant_frame_table(registry, table);
  EXPECT_TRUE(table.query_state.empty());
  EXPECT_TRUE(table.query_position.empty());
}

TEST(PlantFrameTable, CsrPreservesBoundedCellOrderAndPlanarRange) {
  entt::registry registry;
  PlantSpatialIndex index(4.0, 4, 3);
  std::vector<entt::entity> plants;
  for (const auto position : {Vec3{1, 100, 1}, Vec3{-2, 0, 1},
                              Vec3{2, -100, 2}, Vec3{7, 0, 2}, Vec3{18, 0, 2}}) {
    const auto entity = registry.create();
    plants.push_back(entity);
    registry.emplace<TransformComponent>(entity, TransformComponent{position});
    registry.emplace<PlantComponent>(entity, PlantComponent{.energy = 10.0, .alive = true});
    registry.emplace<EntityStableIdComponent>(entity,
        EntityStableIdComponent{100 - plants.size()});
  }
  index.rebuild(registry);
  PlantFrameTable table;
  rebuild_plant_frame_table(registry, table, &index);
  ASSERT_EQ(table.spatial_offsets.size(), 4U * 3U + 1U);
  ASSERT_EQ(table.spatial_rows.size(), plants.size());
  for (const auto center : {Vec3{0, 0, 0}, Vec3{5, 500, 2}, Vec3{17, 0, 2}}) {
    std::vector<std::pair<entt::entity, double>> legacy, dense;
    index.for_each_in_radius(registry, center, 5.0,
        [&](entt::entity entity, double distance) { legacy.emplace_back(entity, distance); });
    for_each_frame_plant_in_radius(table, center, 5.0,
        [&](std::size_t row, double distance) { dense.emplace_back(table.entity[row], distance); });
    EXPECT_EQ(dense, legacy);
  }
  // A published query must remain usable after the authoritative ECS changes.
  registry.destroy(plants.front());
  std::vector<entt::entity> snapshot_entities;
  for_each_frame_plant_in_radius(table, Vec3{}, 5.0,
      [&](std::size_t row, double) { snapshot_entities.push_back(table.entity[row]); });
  EXPECT_NE(std::find(snapshot_entities.begin(), snapshot_entities.end(), plants.front()),
            snapshot_entities.end());
  index.rebuild(registry);
  rebuild_plant_frame_table(registry, table, &index);
  EXPECT_EQ(table.spatial_rows.size(), plants.size() - 1);
}

TEST(CreatureFrameTable, IncludesSpatialNeighborsWithoutGenomes) {
  entt::registry registry;
  const auto observer = make_creature(registry, Vec3{}, false);
  const auto neighbor = make_creature(registry, Vec3{1.0, 0.0, 0.0}, true);
  registry.emplace<GenomeHandleComponent>(observer, GenomeHandleComponent{1});
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1);
  ASSERT_EQ(table.size(), 2U);
  const auto row = static_cast<std::size_t>(
      std::find(table.entity.begin(), table.entity.end(), observer) - table.entity.begin());
  std::vector<entt::entity> neighbors;
  for_each_frame_creature_in_radius(table, row, 2.0,
      [&](const CreatureFrameCandidate& candidate, double) { neighbors.push_back(candidate.entity); });
  EXPECT_EQ(neighbors, std::vector<entt::entity>{neighbor});
}

TEST(CreatureFrameTable, PublishedGridRetainsConfiguredMembershipWithCurrentPositions) {
  entt::registry registry;
  CreatureSpatialIndex index(2.5);
  const auto observer = make_creature(registry, Vec3{8.0, 0.0, 0.0}, false);
  const auto moving = make_creature(registry, Vec3{1.0, 0.0, 0.0}, true);
  make_creature(registry, Vec3{8.0, 1.0, 1.0}, true);
  index.rebuild(registry);
  // Physics may move an entity after grid rebuild, before feeding queries.
  registry.get<TransformComponent>(moving).position.x = 9.0;
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1, &index);
  EXPECT_EQ(table.spatial_cell_size, 2.5);
  const auto row = table.row_by_entity_index[entt::to_entity(observer)];
  for (const double radius : {2.0, 20.0}) {
    std::vector<std::pair<entt::entity, double>> legacy, dense;
    index.for_each_in_radius(registry, Vec3{8.0, 0.0, 0.0}, radius,
        [&](entt::entity entity, double distance) {
          if (entity != observer) legacy.emplace_back(entity, distance);
        });
    for_each_frame_creature_in_radius(table, row, radius,
        [&](const CreatureFrameCandidate& candidate, double distance) {
          dense.emplace_back(candidate.entity, distance);
        });
    EXPECT_EQ(dense, legacy);
    if (radius == 2.0) {
      EXPECT_EQ(std::count_if(dense.begin(), dense.end(),
          [&](const auto& candidate) { return candidate.first == moving; }), 0);
    }
  }
}

TEST(CreatureFrameTable, RebuildsStableAlignedRows) {
  entt::registry registry;
  const auto late = make_creature(registry, Vec3{9.0, 1.0, -2.0}, true);
  const auto early = make_creature(registry, Vec3{-3.0, 2.0, 4.0}, false);
  registry.emplace<GenomeHandleComponent>(late, GenomeHandleComponent{2});
  registry.emplace<GenomeHandleComponent>(early, GenomeHandleComponent{1});
  registry.emplace<EntityStableIdComponent>(late, EntityStableIdComponent{20});
  registry.emplace<EntityStableIdComponent>(early, EntityStableIdComponent{10});
  registry.get<KinematicsComponent>(late).linear_velocity = Vec3{1.0, 2.0, 3.0};
  registry.get<MetabolismComponent>(early).energy = 42.0;

  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 3, 5);

  ASSERT_EQ(table.size(), 2U);
  EXPECT_EQ(table.stable_id[0], 10U);
  EXPECT_EQ(table.stable_id[1], 20U);
  EXPECT_EQ(table.entity[0], early);
  EXPECT_EQ(table.entity[1], late);
  EXPECT_FLOAT_EQ(table.pos_x[0], -3.0F);
  EXPECT_FLOAT_EQ(table.energy[0], 42.0F);
  EXPECT_FLOAT_EQ(table.vel_x[1], 1.0F);
  EXPECT_FLOAT_EQ(table.vel_y[1], 2.0F);
  EXPECT_FLOAT_EQ(table.vel_z[1], 3.0F);
  EXPECT_EQ(table.diet[0], static_cast<std::uint8_t>(DietType::Herbivore));
  EXPECT_EQ(table.diet[1], static_cast<std::uint8_t>(DietType::Carnivore));
  EXPECT_FLOAT_EQ(table.sensory_acuity[0], 1.0F);
  EXPECT_FLOAT_EQ(table.niche_width[1], 1.0F);
  EXPECT_EQ(table.reproduction_ready[0], 0U);
  EXPECT_EQ(table.mate_signal_ready[1], 0U);
  EXPECT_EQ(table.vision_bucket[0], 1U);
  EXPECT_EQ(table.vision_bucket[1], 2U);
  EXPECT_EQ(table.brain_bucket[0], 0U);
  EXPECT_EQ(table.brain_bucket[1], 0U);
  std::vector<std::size_t> neighbors;
  for_each_frame_creature_in_radius(table, 0, 20.0,
      [&](const CreatureFrameCandidate& candidate, double distance_sq) {
        EXPECT_GE(distance_sq, 0.0);
        neighbors.push_back(candidate.row);
      });
  ASSERT_EQ(neighbors.size(), 1U);
  EXPECT_EQ(neighbors[0], 1U);
}

TEST(CreatureFrameTable, RebuildReplacesSpatialRowsAfterEntityRemoval) {
  entt::registry registry;
  const auto a = make_creature(registry, Vec3{0, 0, 0}, false);
  const auto b = make_creature(registry, Vec3{4, 0, 0}, false);
  registry.emplace<GenomeHandleComponent>(a, GenomeHandleComponent{1});
  registry.emplace<GenomeHandleComponent>(b, GenomeHandleComponent{2});
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1);
  ASSERT_EQ(table.spatial_rows.size(), 2U);
  registry.destroy(b);
  for (int iteration = 0; iteration < 3; ++iteration) {
    rebuild_creature_frame_table(registry, table, 1, 1);
    ASSERT_EQ(table.size(), 1U);
    ASSERT_EQ(table.spatial_rows.size(), 1U);
    ASSERT_EQ(table.spatial_offsets.size(), 2U);
    EXPECT_EQ(table.spatial_offsets.front(), 0U);
    EXPECT_EQ(table.spatial_offsets.back(), 1U);
    EXPECT_EQ(table.spatial_rows.front(), 0U);
    EXPECT_EQ(table.spatial_cell_x.size(), 1U);
    EXPECT_EQ(table.spatial_cell_z.size(), 1U);
    for_each_frame_creature_in_radius(table, 0, 100.0,
        [](const CreatureFrameCandidate&, double) { ADD_FAILURE() << "Stale neighbor"; });
  }
  registry.destroy(a);
  rebuild_creature_frame_table(registry, table, 1, 1);
  EXPECT_TRUE(table.spatial_rows.empty());
  ASSERT_EQ(table.spatial_offsets.size(), 1U);
  EXPECT_EQ(table.spatial_offsets.front(), 0U);
}

TEST(CreatureFrameTable, QueryPreservesLegacyPrecisionAndReductionOrder) {
  entt::registry registry;
  std::vector<entt::entity> entities;
  // Stable row order deliberately differs from ECS insertion order. Positions
  // straddle a cell boundary and cannot be represented exactly as floats.
  for (const double x : {0.1, 0.2, 0.3, 3.99999999, 4.00000001, -0.1}) {
    const auto entity = make_creature(registry, Vec3{x, 0.1, 0.2}, false);
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1});
    registry.emplace<EntityStableIdComponent>(entity,
        EntityStableIdComponent{100 + entities.size()});
    entities.push_back(entity);
  }
  registry.get<MetabolismComponent>(entities[2]).energy = 0.0;
  CreatureFrameTable table;
  CreatureSpatialIndex legacy;
  for (int iteration = 0; iteration < 2; ++iteration) {
    legacy.rebuild(registry);
    rebuild_creature_frame_table(registry, table, 1, 1);
    for (std::size_t observer = 0; observer < table.size(); ++observer) {
      for (const double radius : {0.1, 3.9, 10.0}) {
        std::vector<std::pair<entt::entity, double>> expected, actual;
        legacy.for_each_in_radius(registry, table.query_position[observer], radius,
            [&](entt::entity entity, double distance) {
              if (entity != table.entity[observer]) expected.emplace_back(entity, distance);
            });
        for_each_frame_creature_in_radius(table, observer, radius,
            [&](const CreatureFrameCandidate& candidate, double distance) {
              actual.emplace_back(candidate.entity, distance);
            });
        EXPECT_EQ(actual, expected);
      }
    }
    registry.destroy(entities.back());
    entities.pop_back();
  }
}

TEST(CreatureFrameTable, SpatialQueriesHandleNonFinitePositionsAndHugeRadii) {
  entt::registry registry;
  for (const double x : {0.0, 4.0, std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN(), 1e20}) {
    const auto entity = make_creature(registry, Vec3{x, 0, 0}, false);
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1});
  }
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1);
  ASSERT_EQ(table.spatial_rows.size(), 2U);
  std::size_t hits = 0;
  for_each_frame_creature_in_radius(table, 0, std::numeric_limits<double>::max(),
      [&](const CreatureFrameCandidate& candidate, double distance) {
        EXPECT_DOUBLE_EQ(candidate.position.x, 4.0);
        EXPECT_DOUBLE_EQ(distance, 16.0);
        ++hits;
      });
  EXPECT_EQ(hits, 1U);
  for_each_frame_creature_in_radius(table, 2, 100.0,
      [](const CreatureFrameCandidate&, double) { ADD_FAILURE() << "Invalid observer"; });
}

TEST(CreatureFrameTable, QueryStateRetainsExactValuesAndOwnsItsSnapshot) {
  entt::registry registry;
  const auto entity = make_creature(registry, {1.0, 0.0, 2.0}, false);
  registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1});
  const double exact = std::nextafter(42.0, 43.0);
  registry.get<MetabolismComponent>(entity).energy = exact;
  auto& ecology = registry.emplace<EcologicalTraitComponent>(entity);
  ecology.exploration_when_memory_flat = std::nextafter(1.0, 2.0);
  registry.emplace<CarnivoreTag>(entity); // Tag overrides the herbivore diet.
  auto& readiness = registry.emplace<ReproductionReadinessComponent>(entity);
  readiness.evaluation_tick = 7;
  readiness.mate_signal_ready = true;
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1);
  ASSERT_EQ(table.query_state.size(), 1U);
  EXPECT_EQ(table.query_state[0].energy, exact);
  EXPECT_NE(static_cast<double>(table.energy[0]), exact);
  EXPECT_EQ(table.query_state[0].ecology.exploration_when_memory_flat,
            ecology.exploration_when_memory_flat);
  EXPECT_TRUE(table.query_state[0].carnivore);
  EXPECT_TRUE(table.query_state[0].mate_signal_ready);
  EXPECT_EQ(table.query_state[0].readiness_tick, 7U);
  registry.get<MetabolismComponent>(entity).energy = 0.0;
  registry.remove<EcologicalTraitComponent>(entity);
  EXPECT_EQ(table.query_state[0].energy, exact);
  EXPECT_TRUE(table.query_state[0].has_ecology);
  rebuild_creature_frame_table(registry, table, 1, 1);
  EXPECT_EQ(table.query_state[0].energy, 0.0);
  EXPECT_FALSE(table.query_state[0].has_ecology);
}

TEST(VisionSystem, DensePlantQueriesMatchLegacyExactSnapshots) {
  auto run = [](bool dense) {
    entt::registry registry;
    SimulationWorld world(registry);
    world.initialize_spatial_indexes(2.0, 16, 16, 4.0);
    make_creature(registry, Vec3{3.0, 0.0, 3.0}, false);
    for (int i = 0; i < 12; ++i) {
      const auto entity = registry.create();
      registry.emplace<TransformComponent>(entity,
          TransformComponent{Vec3{double(i - 2), double(i * 10), double(i % 4)}});
      registry.emplace<PlantComponent>(entity,
          PlantComponent{.energy = std::nextafter(10.0 + i, 100.0),
                         .max_energy = 30.123456789, .radius = 0.5123456789,
                         .alive = i % 3 != 0});
      registry.emplace<EntityStableIdComponent>(entity, EntityStableIdComponent{100U - unsigned(i)});
    }
    world.creature_spatial_index()->rebuild(registry);
    world.plant_spatial_index()->rebuild(registry);
    if (dense) {
      world.ensure_hot_frame_tables();
      rebuild_plant_frame_table(registry, *world.plant_frame_table(), world.plant_spatial_index());
    }
    RuntimeAiState ai;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::RefreshDerivedState, nullptr, &world, &ai);
    context.prepare_caches();
    context.begin_ai_tick();
    VisionSystem{}.tick(context);
    return digest_live_ai_state(registry, ai);
  };
  EXPECT_EQ(run(true), run(false));
}

TEST(VisionSystem, DenseCreatureQueriesMatchLegacyExactSnapshots) {
  auto run = [](bool dense) {
    entt::registry registry;
    SimulationWorld world(registry);
    world.initialize_spatial_indexes(2.0, 16, 16, 4.0);
    for (int i = 0; i < 12; ++i) {
      const auto entity = make_creature(registry, {double(i - 5), 0.0, double(i % 3)}, i % 2);
      registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{std::uint64_t(i + 1)});
      registry.get<MetabolismComponent>(entity).energy = std::nextafter(42.0 + i, 100.0);
      registry.get<MetabolismComponent>(entity).max_energy = 99.123456789;
      if (i % 3) registry.emplace<EcologicalTraitComponent>(entity).reach = 0.123456789 + i;
      auto& ready = registry.emplace<ReproductionReadinessComponent>(entity);
      ready.evaluation_tick = i % 2 ? 6 : 5;
      ready.mate_signal_ready = true;
    }
    world.creature_spatial_index()->rebuild(registry);
    world.plant_spatial_index()->rebuild(registry);
    if (dense) {
      world.ensure_hot_frame_tables();
      rebuild_creature_frame_table(registry, *world.creature_frame_table(), 1, 1);
    }
    RuntimeAiState ai;
    SimulationContext context(registry, 1.0/60.0, 7.0/60.0, 7,
                              FramePhase::RefreshDerivedState, nullptr, &world, &ai);
    context.prepare_caches();
    context.begin_ai_tick();
    VisionSystem{}.tick(context);
    return digest_live_ai_state(registry, ai);
  };
  EXPECT_EQ(run(false), run(true));
}

TEST(VisionSystem, CompetitionOutsideVisualRangeSurvivesBearingCulling) {
  entt::registry registry;
  SimulationWorld world(registry);
  world.initialize_spatial_indexes(2.0, 16, 16, 4.0);
  const auto observer = make_creature(registry, {0.0, 0.0, 0.0}, false);
  const auto neighbor = make_creature(registry, {18.0, 0.0, 0.0}, false);
  for (const auto entity : {observer, neighbor}) {
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1});
    registry.emplace<EcologicalTraitComponent>(entity);
  }
  refresh_derived_state(registry, &world);
  RuntimeAiState ai;
  SimulationContext context(registry, 1.0/60.0, 0.0, 0,
                            FramePhase::RefreshDerivedState, nullptr, &world, &ai);
  context.prepare_caches();
  context.begin_ai_tick();
  VisionSystem{}.tick(context);
  const auto* snapshot = ai.perception.try_get(observer);
  ASSERT_NE(snapshot, nullptr);
  EXPECT_GT(snapshot->local_competition_pressure, 0.0);
  EXPECT_EQ(snapshot->nearest_ready_mate_dist_norm, 1.0);
  EXPECT_EQ(snapshot->nearest_prey_dist_norm, 1.0);
}

TEST(CreatureFrameTable, PhaseQueriesShareGridAndValidateGenerationsForNewObservers) {
  entt::registry registry;
  CreatureSpatialIndex index(2.5);
  const auto neighbor = make_creature(registry, Vec3{1.0, 0.0, 0.0}, false);
  const auto removed = make_creature(registry, Vec3{2.0, 0.0, 0.0}, false);
  index.rebuild(registry);
  CreatureFrameTable table;
  rebuild_creature_frame_table(registry, table, 1, 1, &index);
  const auto observer = make_creature(registry, Vec3{}, false);
  registry.destroy(removed);
  const auto replacement = make_creature(registry, Vec3{0.5, 0.0, 0.0}, false);
  registry.get<TransformComponent>(neighbor).position.x = 1.5;
  CreaturePhaseQueries queries;
  queries.refresh(registry, &index, &table);
  EXPECT_EQ(queries.table, &table);
  std::vector<std::pair<entt::entity, double>> actual, expected;
  queries.for_each(Vec3{}, observer, 3.0,
      [&](std::size_t, entt::entity entity, double distance) { actual.emplace_back(entity, distance); });
  index.for_each_in_radius(registry, Vec3{}, 3.0,
      [&](entt::entity entity, double distance) { if (entity != observer) expected.emplace_back(entity, distance); });
  EXPECT_EQ(actual, expected);
  ASSERT_EQ(actual.size(), 1U);
  EXPECT_EQ(actual.front().first, neighbor);
  EXPECT_EQ(actual.front().second, 2.25);
  EXPECT_EQ(table.query_position[table.row_by_entity_index[entt::to_entity(neighbor)]].x, 1.0);
  index.rebuild(registry);
  queries.refresh(registry, &index, &table);
  EXPECT_NE(queries.table, &table); // Standalone index rebuild invalidates publication.
  actual.clear();
  queries.for_each(Vec3{}, observer, 3.0,
      [&](std::size_t, entt::entity entity, double distance) { actual.emplace_back(entity, distance); });
  EXPECT_EQ(actual.size(), 2U);
  EXPECT_TRUE(std::any_of(actual.begin(), actual.end(),
      [&](const auto& item) { return item.first == replacement; }));
}

TEST(VisionSystem, RayPreySenseSeesOnlyCreaturesNotHiddenBehindPlants) {
  // A predator looks along +x: a herbivore at 6 m in the open is seen; the same herbivore
  // behind a plant canopy at 3 m is not. A carnivore in view is reported to the herbivore.
  for (const bool plant_in_between : {false, true}) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->ray_prey_sense = true;
    world.set_evolution_tuning(std::move(tuning));

    const entt::entity predator = make_creature(registry, Vec3{0.0, 0.0, 0.0}, true);
    const entt::entity herb = make_creature(registry, Vec3{6.0, 0.0, 0.0}, false);
    registry.get<HeadingComponent>(herb).forward = Vec3{-1.0, 0.0, 0.0};
    if (plant_in_between) {
      const entt::entity plant = registry.create();
      registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{3.0, 0.0, 0.0}});
      registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 10.0, .max_energy = 20.0,
                                                             .radius = 1.0, .alive = true});
    }
    refresh_derived_state(registry, &world);

    VisionSystem system;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::RefreshDerivedState, nullptr, &world);
    system.tick(context);

    const auto *pred_snap = context.perception().try_get(predator);
    const auto *herb_snap = context.perception().try_get(herb);
    ASSERT_NE(pred_snap, nullptr);
    ASSERT_NE(herb_snap, nullptr);
    if (plant_in_between) {
      EXPECT_EQ(pred_snap->sight.prey, entt::entity{entt::null});
      EXPECT_FALSE(herb_snap->threat_present);
    } else {
      EXPECT_EQ(pred_snap->sight.prey, herb);
      EXPECT_EQ(herb_snap->sight.predator, predator);
      EXPECT_TRUE(herb_snap->threat_present);
      EXPECT_LT(herb_snap->threat_direction.x, -0.99);  // toward the predator
    }
  }
}

TEST(VisionSystem, RayPreySenseTargetsTheNearestHuntableHerbivore) {
  // A protected juvenile 3 m ahead and an adult 6 m out at 30 degrees, on different rays. The
  // chase goes to the adult; once juveniles are prey it goes to the nearer juvenile.
  for (const bool juveniles_are_prey : {false, true}) {
    entt::registry registry;
    SimulationWorld world{registry};
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->ray_prey_sense = true;
    tuning->juveniles_are_prey = juveniles_are_prey;
    world.set_evolution_tuning(std::move(tuning));

    const entt::entity predator = make_creature(registry, Vec3{0.0, 0.0, 0.0}, true);
    const entt::entity juvenile = make_creature(registry, Vec3{3.0, 0.0, 0.0}, false);
    registry.emplace<LifecycleComponent>(juvenile).reproduction_allowed = false;
    const entt::entity adult = make_creature(registry, Vec3{5.196, 0.0, 3.0}, false);
    registry.emplace<LifecycleComponent>(adult).reproduction_allowed = true;
    refresh_derived_state(registry, &world);

    VisionSystem system;
    SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                              FramePhase::RefreshDerivedState, nullptr, &world);
    system.tick(context);

    const auto *snap = context.perception().try_get(predator);
    ASSERT_NE(snap, nullptr);
    EXPECT_EQ(snap->sight.prey, juveniles_are_prey ? juvenile : adult);
  }
}

TEST(VisionSystem, RayMateCueReportsOnlyReadyMatesTheRaysEndOn) {
  // Default: a ready mate 32 m away (beyond the 15 m range) is reported. With the ray mate cue it
  // is not; a ready mate 6 m ahead is, with the right bearing.
  for (const bool ray_mate_cue : {false, true}) {
    for (const double distance : {6.0, 30.0}) {
      entt::registry registry;
      SimulationWorld world{registry};
      world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
      auto tuning = std::make_unique<EvolutionTuning>();
      tuning->ray_mate_cue = ray_mate_cue;
      world.set_evolution_tuning(std::move(tuning));
      const entt::entity observer = make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
      const entt::entity mate = make_creature(registry, Vec3{distance, 0.0, 0.5}, false);
      registry.emplace<ReproductionReadinessComponent>(
          mate, ReproductionReadinessComponent{.evaluation_tick = 9, .timer_ready = true,
                                               .feeding_ready = true, .mate_signal_ready = true});
      refresh_derived_state(registry, &world);
      VisionSystem system;
      SimulationContext context(registry, 1.0 / 60.0, 0.0, 10,
                                FramePhase::RefreshDerivedState, nullptr, &world);
      system.tick(context);
      const auto *snap = context.perception().try_get(observer);
      ASSERT_NE(snap, nullptr);
      const bool expect_cue = !ray_mate_cue || distance < 15.0;
      EXPECT_EQ(snap->nearest_ready_mate_dist_norm < 1.0, expect_cue)
          << "ray_mate_cue " << ray_mate_cue << " distance " << distance;
      if (expect_cue) {
          EXPECT_GT(snap->nearest_ready_mate_bearing_rel, 0.0);
      }
    }
  }
}

TEST(VisionSystem, RayFoodSenseKnowsOnlyPlantsInViewOrReach) {
  // A food plant 6 m behind the observer: by default its payoff is sensed; with the ray food
  // sense it is not. The same plant 6 m ahead is sensed either way.
  for (const bool ray_food_sense : {false, true}) {
    for (const double x : {-6.0, 6.0}) {
      entt::registry registry;
      SimulationWorld world{registry};
      world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
      EvolutionTuning tuning{};
      tuning.enable_food_payoff_sensors = true;
      tuning.ray_food_sense = ray_food_sense;
      world.set_evolution_tuning(std::make_unique<EvolutionTuning>(tuning));
      const entt::entity observer = make_creature(registry, Vec3{0.0, 0.0, 0.0}, false);
      const entt::entity plant = registry.create();
      registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{x, 0.0, 0.0}});
      registry.emplace<PlantComponent>(plant, PlantComponent{.energy = 20.0, .max_energy = 20.0,
                                                             .radius = 0.5, .alive = true});
      refresh_derived_state(registry, &world);
      VisionSystem system;
      SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
                                FramePhase::RefreshDerivedState, nullptr, &world);
      system.tick(context);
      const auto *snap = context.perception().try_get(observer);
      ASSERT_NE(snap, nullptr);
      const bool expect_sensed = !ray_food_sense || x > 0.0;
      EXPECT_EQ(snap->positive_food_confidence > 0.0, expect_sensed)
          << "ray_food_sense " << ray_food_sense << " x " << x;
    }
  }
}

namespace {

// Optical microcosm for canopy stealth (EVOL_CANOPY_STEALTH): a flat 64 m world of 4 m patches.
// The observer stands at (20.5, 22) facing +x with the helper's 15 m range, so 0.25R and 0.75R
// ahead and 0.25R behind fall in three different patches, none of them the observer's.
constexpr double kArenaRange = 15.0;
constexpr double kArenaCell = 4.0;
const Vec3 kArenaEye{20.5, 0.0, 22.0};

struct CoverArena {
  entt::registry registry;
  SimulationWorld world{registry};
  std::size_t tick{0};

  CoverArena(bool ray_prey_sense, bool canopy_stealth, std::uint32_t num_rays = 8) {
    world.initialize_spatial_indexes(2.0, 1, 1, 2.0);
    world.set_plant_species_registry(std::make_unique<PlantSpeciesRegistry>());
    PatchEcologyConfig config{};
    config.enabled = true;
    config.cell_size = kArenaCell;
    auto grid = std::make_unique<EcoPatchGrid>(config);
    grid->resize_for_world(64.0, 64.0);
    world.set_eco_patch_grid(std::move(grid));
    auto tuning = std::make_unique<EvolutionTuning>();
    tuning->ray_prey_sense = ray_prey_sense;
    tuning->canopy_stealth = canopy_stealth;
    world.set_evolution_tuning(std::move(tuning));
    rays = num_rays;
  }

  entt::entity animal(const Vec3 &pos, bool carnivore) {
    const entt::entity e = make_creature(registry, pos, carnivore);
    registry.get<VisionComponent>(e).num_rays = rays;
    // Full-health adults: huntable under every juvenile rule.
    registry.emplace<LifecycleComponent>(e).reproduction_allowed = true;
    return e;
  }

  // Gives the patch holding `pos` canopy cover c = 1 - exp(-sum LAI). The canopy is real plant
  // leaf area, then the plants are killed so they cannot block a ray: only the cover remains.
  double set_cover(const Vec3 &pos, double cover) {
    auto *grid = world.eco_patch_grid();
    const auto refresh = [&] {
      for (const entt::entity plant : canopy) registry.get<PlantComponent>(plant).alive = true;
      grid->refresh_plant_aggregates(registry, 4.0, world.plant_species_registry());
    };
    const entt::entity probe = registry.create();
    registry.emplace<TransformComponent>(probe, TransformComponent{pos});
    registry.emplace<PlantComponent>(probe, PlantComponent{.energy = 20.0, .max_energy = 20.0,
                                                           .alive = true, .development = 1.0});
    refresh();
    const double lai_one = -std::log(1.0 - grid->canopy_cover(grid->patch_at(pos)));
    const double lai_target = -std::log(1.0 - cover);
    const int plants = static_cast<int>(std::ceil(lai_target / lai_one));
    registry.get<PlantComponent>(probe).energy = 20.0 * lai_target / (plants * lai_one);
    canopy.push_back(probe);
    for (int i = 1; i < plants; ++i) {
      const entt::entity extra = registry.create();
      registry.emplace<TransformComponent>(extra, TransformComponent{pos});
      registry.emplace<PlantComponent>(extra, registry.get<PlantComponent>(probe));
      canopy.push_back(extra);
    }
    refresh();
    for (const entt::entity plant : canopy) registry.get<PlantComponent>(plant).alive = false;
    return grid->canopy_cover(grid->patch_at(pos));
  }

  std::vector<entt::entity> canopy{};

  const PerceptionSnapshot &see(entt::entity observer) {
    refresh_derived_state(registry, &world);
    SimulationContext context(registry, 1.0 / 60.0, 0.0, tick++,
                              FramePhase::RefreshDerivedState, nullptr, &world);
    vision.tick(context);
    snapshots = context.perception();
    const auto *snap = snapshots.try_get(observer);
    EXPECT_NE(snap, nullptr);
    return snap != nullptr ? *snap : empty;
  }

  std::uint32_t rays{8};
  VisionSystem vision{};
  PerceptionCache snapshots{};
  PerceptionSnapshot empty{};
};

bool rays_see(const PerceptionSnapshot &snap, VisionHitType type) {
  for (std::size_t i = 0; i < snap.active_ray_count; ++i) {
    if (snap.vision_rays[i].hit_type == type) return true;
  }
  return false;
}

}  // namespace

TEST(VisionSystem, CanopyStealthOpticalMicrocosmForBothDiets) {
  // Astra's falsification grid: front/behind x target cover 0/0.5 x distance 0.25R/0.75R, with
  // the diets exchanged. Seen only in front, and under c = 0.5 only within R(1 - c) = 0.5R.
  // A held pursuit lock on the target must yield no cue once the rays cannot see it.
  for (const bool observer_carnivore : {true, false}) {
    for (const bool front : {true, false}) {
      for (const double cover : {0.0, 0.5}) {
        for (const double fraction : {0.25, 0.75}) {
          CoverArena arena(true, true);
          const double dx = (front ? 1.0 : -1.0) * fraction * kArenaRange;
          const Vec3 target_pos{kArenaEye.x + dx, 0.0, kArenaEye.z};
          const entt::entity observer = arena.animal(kArenaEye, observer_carnivore);
          const entt::entity target = arena.animal(target_pos, !observer_carnivore);
          if (observer_carnivore) {
            arena.registry.emplace<PursuitComponent>(
                observer, PursuitComponent{.target_entity = target, .engage_distance = 64.0});
          }
          if (cover > 0.0) {
              EXPECT_NEAR(arena.set_cover(target_pos, cover), cover, 1e-12);
          }
          const auto &snap = arena.see(observer);
          const bool expected = front && (cover == 0.0 || fraction == 0.25);
          SCOPED_TRACE(::testing::Message() << "carnivore=" << observer_carnivore << " front="
                       << front << " cover=" << cover << " d/R=" << fraction);
          if (observer_carnivore) {
            EXPECT_EQ(snap.sight.prey == target, expected);
            EXPECT_EQ(rays_see(snap, VisionHitType::Herbivore), expected);
            EXPECT_EQ(snap.pursuit_target == target, expected);
            if (!expected) {
              EXPECT_EQ(snap.pursuit_proximity, 0.0);
              EXPECT_EQ(snap.pursuit_bearing, 0.0);
            } else {
              EXPECT_NEAR(snap.pursuit_proximity, 1.0 - fraction * kArenaRange / 64.0, 1e-12);
            }
          } else {
            EXPECT_EQ(snap.sight.predator == target, expected);
            EXPECT_EQ(rays_see(snap, VisionHitType::Carnivore), expected);
            EXPECT_EQ(snap.threat_present, expected);
          }
          EXPECT_EQ(snap.cover.under, 0.0f);
        }
      }
    }
  }
}

TEST(VisionSystem, RaySenseDropsTheEngineLockOnPreyBehind) {
  // A predator holds an engine pursuit lock on a herbivore 0.25R behind it. Without ray sense
  // the snapshot carries the 360-degree lock to the brain; with it, nothing.
  for (const bool ray_prey_sense : {false, true}) {
    CoverArena arena(ray_prey_sense, false);
    const entt::entity predator = arena.animal(kArenaEye, true);
    const entt::entity prey =
        arena.animal(Vec3{kArenaEye.x - 0.25 * kArenaRange, 0.0, kArenaEye.z}, false);
    arena.registry.emplace<PursuitComponent>(
        predator, PursuitComponent{.target_entity = prey, .engage_distance = 64.0});
    const auto &snap = arena.see(predator);
    EXPECT_FALSE(rays_see(snap, VisionHitType::Herbivore));
    if (ray_prey_sense) {
      EXPECT_EQ(snap.pursuit_target, entt::entity{entt::null});
      EXPECT_EQ(snap.pursuit_proximity, 0.0);
      EXPECT_EQ(snap.pursuit_bearing, 0.0);
    } else {
      EXPECT_EQ(snap.pursuit_target, prey);
      EXPECT_GT(snap.pursuit_proximity, 0.9);
      EXPECT_NEAR(std::abs(snap.pursuit_bearing), 1.0, 1e-12);
    }
  }
}

TEST(VisionSystem, CanopyStealthOcclusionBreaksAnActiveChase) {
  // The prey is acquired 0.75R ahead in the open, then canopy c = 0.5 grows over its patch:
  // the next refresh loses it, so the ray-sense chase (sight.prey) and its pursuit cue end.
  CoverArena arena(true, true);
  const Vec3 prey_pos{kArenaEye.x + 0.75 * kArenaRange, 0.0, kArenaEye.z};
  const entt::entity predator = arena.animal(kArenaEye, true);
  const entt::entity prey = arena.animal(prey_pos, false);
  arena.registry.emplace<PursuitComponent>(predator, PursuitComponent{.engage_distance = 64.0});
  const PerceptionSnapshot chasing = arena.see(predator);
  EXPECT_EQ(chasing.sight.prey, prey);
  EXPECT_EQ(chasing.pursuit_target, prey);
  arena.registry.get<PursuitComponent>(predator).target_entity = prey;  // FeedingSystem's lock
  arena.set_cover(prey_pos, 0.5);
  const auto &hidden = arena.see(predator);
  EXPECT_EQ(hidden.sight.prey, entt::entity{entt::null});
  EXPECT_EQ(hidden.pursuit_target, entt::entity{entt::null});
  EXPECT_EQ(hidden.pursuit_proximity, 0.0);
}

TEST(VisionSystem, CanopyStealthIgnoresTheObserversOwnCover) {
  // Dense canopy over the observer alone hides nothing it looks at; it only reads as UnderCover.
  for (const bool observer_carnivore : {true, false}) {
    CoverArena arena(true, true);
    const entt::entity observer = arena.animal(kArenaEye, observer_carnivore);
    const entt::entity target = arena.animal(
        Vec3{kArenaEye.x + 0.75 * kArenaRange, 0.0, kArenaEye.z}, !observer_carnivore);
    const double c = arena.set_cover(kArenaEye, 0.9);
    const auto &snap = arena.see(observer);
    EXPECT_EQ(observer_carnivore ? snap.sight.prey : snap.sight.predator, target);
    EXPECT_EQ(snap.cover.under, static_cast<float>(c));
  }
}

TEST(VisionSystem, CanopyStealthLeavesConspecificsVisible) {
  // Cover hides only the other diet: a herbivore under c = 0.5 at 0.75R stays on a herbivore's rays.
  CoverArena arena(true, true);
  const Vec3 pos{kArenaEye.x + 0.75 * kArenaRange, 0.0, kArenaEye.z};
  const entt::entity observer = arena.animal(kArenaEye, false);
  arena.animal(pos, false);
  arena.set_cover(pos, 0.5);
  EXPECT_TRUE(rays_see(arena.see(observer), VisionHitType::Herbivore));
}

TEST(VisionSystem, CoverPortsAreMirrorSymmetric) {
  // Canopy straight ahead reads equally on both sides; canopy on the left reads only left.
  // Odd ray counts put the centre ray into both hemifields.
  for (const std::uint32_t rays : {8U, 9U}) {
    for (const bool left_only : {false, true}) {
      CoverArena arena(true, true, rays);
      const entt::entity observer = arena.animal(kArenaEye, false);
      // Rays sample one 4 m cell out. +z is the observer's left when it faces +x: the left
      // canopy patch is reached only by rays 30 degrees or more to the left.
      const Vec3 canopy = left_only ? Vec3{kArenaEye.x + 2.0, 0.0, kArenaEye.z + 3.0}
                                    : Vec3{kArenaEye.x + 6.0, 0.0, kArenaEye.z};
      const auto c = static_cast<float>(arena.set_cover(canopy, 0.5));
      const auto &snap = arena.see(observer);
      SCOPED_TRACE(::testing::Message() << "rays=" << rays << " left_only=" << left_only);
      EXPECT_EQ(snap.cover.under, 0.0f);
      if (left_only) {
        EXPECT_EQ(snap.cover.left, c);
        EXPECT_EQ(snap.cover.right, 0.0f);
      } else {
        EXPECT_EQ(snap.cover.left, snap.cover.right);
        EXPECT_EQ(snap.cover.left, c);
      }
    }
  }
}

TEST(VisionSystem, CanopyStealthOffLeavesSnapshotUntouched) {
  // Switch off: covered prey at 0.75R is seen and no cover port is written.
  CoverArena arena(true, false);
  const Vec3 pos{kArenaEye.x + 0.75 * kArenaRange, 0.0, kArenaEye.z};
  const entt::entity predator = arena.animal(kArenaEye, true);
  const entt::entity prey = arena.animal(pos, false);
  arena.set_cover(pos, 0.5);
  arena.set_cover(kArenaEye, 0.5);
  const auto &snap = arena.see(predator);
  EXPECT_EQ(snap.sight.prey, prey);
  EXPECT_TRUE(snap.cover.empty());
}
