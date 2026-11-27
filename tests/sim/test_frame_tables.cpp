// Hot frame tables: creature and plant rows, their CSR spatial grids and phase queries.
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
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/hot/creature_frame_query.h"
#include "evolution/sim/hot/plant_frame_table.h"
#include "evolution/sim/hot/plant_frame_query.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/job_system.h"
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
