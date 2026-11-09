#include <cstddef>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/plant.h"

#include <gtest/gtest.h>

#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_spatial_query.h"

using namespace evolution::sim;

TEST(PlantSpatialIndex, OutOfBoundsQueryReturnsNoResults) {
    entt::registry registry;
    PlantSpatialIndex index(4.0, 32, 32);

    const entt::entity plant = registry.create();
    registry.emplace<TransformComponent>(plant, TransformComponent{Vec3{8.0, 0.0, 8.0}});
    registry.emplace<PlantComponent>(plant, PlantComponent{});

    index.rebuild(registry);

    std::size_t hit_count = 0;
    index.for_each_in_radius(registry,
                             Vec3{1.0e9, 0.0, 1.0e9},
                             12.0,
                             [&](entt::entity, double) { ++hit_count; });
    EXPECT_EQ(hit_count, 0u);
}
