#include <gtest/gtest.h>

#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/creature_spatial_index.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/job_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"
#include "evolution/sim/temporal_bucketer.h"

#include <memory>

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
  EXPECT_NEAR(snap->pursuit_distance_norm, 0.5, 1e-12);
  EXPECT_NEAR(snap->pursuit_bearing, -0.5, 1e-12);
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
  EXPECT_DOUBLE_EQ(parallel.nearest_plant_dist_norm,
                   serial.nearest_plant_dist_norm);
  EXPECT_DOUBLE_EQ(parallel.nearest_prey_dist_norm,
                   serial.nearest_prey_dist_norm);
  EXPECT_DOUBLE_EQ(parallel.local_competition_pressure,
                   serial.local_competition_pressure);
}
