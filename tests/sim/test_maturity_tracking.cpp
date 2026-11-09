#include <gtest/gtest.h>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/reproduction.h"

#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/maturity_tracking_system.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
namespace {

entt::entity make_creature(entt::registry& registry, double age) {
    const entt::entity entity = registry.create();
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1000 + static_cast<std::uint64_t>(entity)});
    registry.emplace<MetabolismComponent>(entity, MetabolismComponent{.energy = 50.0, .max_energy = 100.0, .age = age});
    registry.emplace<EcologicalFitnessLedgerComponent>(entity);
    return entity;
}

}  // namespace

TEST(MaturityTracking, ParentCreditedOnceWhenChildReachesMaturity) {
    entt::registry registry;
    const entt::entity parent = make_creature(registry, 50.0);
    registry.emplace<LineageComponent>(parent, LineageComponent{.lineage_id = 7, .genome_id = 77});
    const entt::entity child = make_creature(registry, MaturityTrackingSystem::kMaturityAgeSeconds - 1.0);
    registry.emplace<ParentageComponent>(
        child, ParentageComponent{.parent_a = parent, .parent_lineage_a = 7, .birth_time = 0.0});

    MaturityTrackingSystem system;
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 25.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);  // still a juvenile
    EXPECT_EQ(registry.get<EcologicalFitnessLedgerComponent>(parent).matured_offspring, 0U);

    registry.get<MetabolismComponent>(child).age = MaturityTrackingSystem::kMaturityAgeSeconds;
    system.tick(context);
    system.tick(context);  // credited once, not per tick
    EXPECT_EQ(registry.get<EcologicalFitnessLedgerComponent>(parent).matured_offspring, 1U);
    EXPECT_TRUE(registry.get<ParentageComponent>(child).survival_credit_applied);
}

TEST(MaturityTracking, CreaturesWithoutLineageGetAFounderLineage) {
    entt::registry registry;
    const entt::entity founder = make_creature(registry, 3.0);
    MaturityTrackingSystem system;
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 10.0, 0, FramePhase::Accounting, nullptr, &world);
    system.tick(context);
    ASSERT_TRUE(registry.all_of<LineageComponent>(founder));
    EXPECT_DOUBLE_EQ(registry.get<LineageComponent>(founder).birth_time, 7.0);
}

TEST(LineageRegistry, LineageIdIsStableAndDistinctFromGenomeId) {
    LineageRegistry registry;
    const genetics::GenomeId genome_id = 42;
    const LineageId founder_a = registry.create_founder(genome_id);
    const LineageId founder_b = registry.create_founder(genome_id);
    const LineageId child = registry.create_child(founder_a, 0, 43);

    EXPECT_EQ(founder_a, founder_b);
    EXPECT_NE(founder_a, genome_id);
    EXPECT_NE(child, static_cast<LineageId>(43));
    EXPECT_NE(child, founder_a);
    EXPECT_EQ(registry.summary(child).parent_a, founder_a);
}

}  // namespace evolution::sim
