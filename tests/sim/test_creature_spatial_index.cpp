#include <algorithm>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include <map>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "evolution/sim/environment/creature_spatial_index.h"

using namespace evolution::sim;

TEST(CreatureSpatialIndex, QueryReturnsExpectedSubset) {
    entt::registry registry;
    CreatureSpatialIndex index(2.0);

    const entt::entity a = registry.create();
    registry.emplace<TransformComponent>(a, TransformComponent{Vec3{0.0, 0.0, 0.0}});
    registry.emplace<MetabolismComponent>(a);

    const entt::entity b = registry.create();
    registry.emplace<TransformComponent>(b, TransformComponent{Vec3{1.0, 0.0, 1.0}});
    registry.emplace<MetabolismComponent>(b);

    const entt::entity c = registry.create();
    registry.emplace<TransformComponent>(c, TransformComponent{Vec3{10.0, 0.0, 10.0}});
    registry.emplace<MetabolismComponent>(c);

    index.rebuild(registry);

    std::vector<entt::entity> found;
    index.for_each_in_radius(registry, Vec3{0.0, 0.0, 0.0}, 2.0, [&](entt::entity e, double) {
        found.push_back(e);
    });

    EXPECT_EQ(found.size(), 2u);
    EXPECT_NE(std::find(found.begin(), found.end(), a), found.end());
    EXPECT_NE(std::find(found.begin(), found.end(), b), found.end());
    EXPECT_EQ(std::find(found.begin(), found.end(), c), found.end());
}

TEST(CreatureSpatialIndex, EmptyIndexReturnsNoResults) {
    entt::registry registry;
    CreatureSpatialIndex index(2.0);

    std::size_t hit_count = 0;
    index.for_each_in_radius(registry, Vec3{0.0, 0.0, 0.0}, 5.0, [&](entt::entity, double) { ++hit_count; });
    EXPECT_EQ(hit_count, 0u);
}

TEST(CreatureSpatialIndex, BoundaryDistanceIncluded) {
    entt::registry registry;
    CreatureSpatialIndex index(2.0);

    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{Vec3{3.0, 0.0, 4.0}});
    registry.emplace<MetabolismComponent>(e);

    index.rebuild(registry);

    std::size_t hit_count = 0;
    index.for_each_in_radius(registry, Vec3{0.0, 0.0, 0.0}, 5.0, [&](entt::entity, double) { ++hit_count; });
    EXPECT_EQ(hit_count, 1u);
}

TEST(CreatureSpatialIndex, RebuildDeterministicForIdenticalPositions) {
    entt::registry registry;
    CreatureSpatialIndex index(2.5);

    for (int i = 0; i < 30; ++i) {
        const entt::entity e = registry.create();
        registry.emplace<TransformComponent>(e,
                                             TransformComponent{Vec3{static_cast<double>(i % 7), 0.0, static_cast<double>(i / 7)}});
        registry.emplace<MetabolismComponent>(e);
    }

    auto run_query = [&]() {
        std::vector<entt::entity> result;
        index.rebuild(registry);
        index.for_each_in_radius(registry, Vec3{3.0, 0.0, 2.0}, 3.5, [&](entt::entity e, double) {
            result.push_back(e);
        });
        std::sort(result.begin(), result.end());
        return result;
    };

    const auto first = run_query();
    const auto second = run_query();
    EXPECT_EQ(first, second);
}

TEST(CreatureSpatialIndex, OutOfBoundsQueryReturnsNoResults) {
    entt::registry registry;
    CreatureSpatialIndex index(2.0);

    const entt::entity e = registry.create();
    registry.emplace<TransformComponent>(e, TransformComponent{Vec3{3.0, 0.0, 4.0}});
    registry.emplace<MetabolismComponent>(e);

    index.rebuild(registry);

    std::size_t hit_count = 0;
    index.for_each_in_radius(registry,
                             Vec3{1.0e9, 0.0, 1.0e9},
                             10.0,
                             [&](entt::entity, double) { ++hit_count; });
    EXPECT_EQ(hit_count, 0u);
}

TEST(CreatureSpatialIndex, SparseAndDenseQueriesPreserveLegacyOrderAndDistances) {
    entt::registry registry;
    CreatureSpatialIndex index(4.0);
    std::vector<entt::entity> entities;
    for (int i = 0; i < 480; ++i) {
        const auto entity = registry.create();
        entities.push_back(entity);
        // Dense cells with multiple occupants, sparse outer cells, and negatives.
        const double spacing = i < 400 ? 1.5 : 25.0;
        registry.emplace<TransformComponent>(entity, TransformComponent{
            Vec3{(i % 20 - 10) * spacing, static_cast<double>(i % 3),
                 (i / 20 - 10) * spacing}});
        registry.emplace<MetabolismComponent>(entity);
    }

    for (int rebuild = 0; rebuild < 2; ++rebuild) {
        index.rebuild(registry);
        // Ordered map is an independent oracle for legacy row-major grid probes
        // and the ECS insertion order within each cell.
        std::map<std::pair<int, int>, std::vector<entt::entity>> legacy_cells;
        for (const auto entity : registry.view<TransformComponent, MetabolismComponent>()) {
            if (registry.get<MetabolismComponent>(entity).energy <= 0.0) continue;
            const auto& pos = registry.get<TransformComponent>(entity).position;
            legacy_cells[{static_cast<int>(std::floor(pos.z / 4.0)),
                          static_cast<int>(std::floor(pos.x / 4.0))}].push_back(entity);
        }
        if (rebuild == 0) {
            // Queries must retain the old live-state checks between rebuilds.
            registry.destroy(entities[0]);
            registry.remove<TransformComponent>(entities[1]);
            registry.get<MetabolismComponent>(entities[2]).energy = 0.0;
            registry.get<TransformComponent>(entities[3]).position.x += 3.0;
        }
        for (const Vec3 center : {Vec3{0.0, 0.0, 0.0}, Vec3{-12.0, 2.0, -12.0},
                                  Vec3{200.0, 0.0, 250.0}}) {
            for (const double radius : {0.0, 3.0, 20.0, 128.0, 600.0}) {
                std::vector<std::pair<entt::entity, double>> expected, actual;
                for (const auto& [key, cell] : legacy_cells) {
                    if (key.first < std::floor((center.z - radius) / 4.0) ||
                        key.first > std::floor((center.z + radius) / 4.0) ||
                        key.second < std::floor((center.x - radius) / 4.0) ||
                        key.second > std::floor((center.x + radius) / 4.0)) continue;
                    for (const auto entity : cell) {
                        if (!registry.valid(entity)) continue;
                        const auto* transform = registry.try_get<TransformComponent>(entity);
                        const auto* metabolism = registry.try_get<MetabolismComponent>(entity);
                        if (!transform || !metabolism || metabolism->energy <= 0.0) continue;
                        const Vec3 delta = transform->position - center;
                        const double distance = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
                        if (distance <= radius * radius) expected.emplace_back(entity, distance);
                    }
                }
                index.for_each_in_radius(registry, center, radius,
                    [&](entt::entity entity, double distance) { actual.emplace_back(entity, distance); });
                EXPECT_EQ(actual, expected) << "rebuild=" << rebuild << " radius=" << radius;
            }
        }
    }
    index.clear();
    index.for_each_in_radius(registry, Vec3{}, 1000.0,
                             [](entt::entity, double) { ADD_FAILURE() << "Cleared index returned a hit"; });
}
