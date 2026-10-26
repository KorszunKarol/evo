#include <gtest/gtest.h>

#include <algorithm>

#include "evolution/sim/evolution_pressure_system.h"
#include "evolution/sim/lineage_registry.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
namespace {

entt::entity make_creature(entt::registry& registry,
                           double age,
                           std::uint32_t feeding_events,
                           double net_energy) {
    const entt::entity entity = registry.create();
    registry.emplace<GenomeHandleComponent>(entity, GenomeHandleComponent{1000 + static_cast<std::uint64_t>(entity)});
    registry.emplace<MetabolismComponent>(entity, MetabolismComponent{.energy = 50.0, .max_energy = 100.0, .age = age});
    auto& ledger = registry.emplace<EcologicalFitnessLedgerComponent>(entity);
    ledger.net_resource_energy[static_cast<std::size_t>(EcologyResourceBucket::Grass)] = net_energy;
    ledger.gross_resource_energy[static_cast<std::size_t>(EcologyResourceBucket::Grass)] = std::max(0.0, net_energy);
    ledger.feeding_events = feeding_events;
    registry.emplace<FeedingExperienceComponent>(
        entity, FeedingExperienceComponent{.successful_feeds = feeding_events});
    return entity;
}

}  // namespace

TEST(EvolutionPressureSystem, DefaultConfigIsObservational) {
    const EcologicalSelectionConfig config;

    EXPECT_EQ(config.mode, EcologicalSelectionMode::Shadow);
}

TEST(EvolutionPressureSystem, OffModeKeepsSelectionNeutral) {
    entt::registry registry;
    const entt::entity entity = make_creature(registry, 40.0, 10, 50.0);
    auto& ledger = registry.get<EcologicalFitnessLedgerComponent>(entity);
    ledger.ecological_score = 2.0;
    ledger.selection_multiplier = 1.4;

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Off;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 0.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);

    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(entity).ecological_score, 0.0);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(entity).selection_multiplier, 1.0);
}

TEST(EvolutionPressureSystem, ExcludesImmatureAndUnderSampledCreatures) {
    entt::registry registry;
    const entt::entity newborn = make_creature(registry, 2.0, 10, 100.0);
    const entt::entity under_sampled = make_creature(registry, 40.0, 1, 100.0);

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Shadow;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 0.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);

    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(newborn).ecological_score, 0.0);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(under_sampled).ecological_score, 0.0);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(newborn).selection_multiplier, 1.0);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(under_sampled).selection_multiplier, 1.0);
}

TEST(EvolutionPressureSystem, RarityRequiresPositiveNetReturnAndMultiplierClamps) {
    entt::registry registry;
    const entt::entity low_return = make_creature(registry, 40.0, 8, 0.25);
    const entt::entity high_return = make_creature(registry, 40.0, 8, 100.0);

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Shadow;
    config.alpha = 10.0;
    config.min_net_return_for_rarity = 1.0;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 0.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);

    const auto& low = registry.get<EcologicalFitnessLedgerComponent>(low_return);
    const auto& high = registry.get<EcologicalFitnessLedgerComponent>(high_return);
    EXPECT_LE(low.selection_multiplier, config.max_multiplier);
    EXPECT_GE(low.selection_multiplier, config.min_multiplier);
    EXPECT_LE(high.selection_multiplier, config.max_multiplier);
    EXPECT_GE(high.selection_multiplier, config.min_multiplier);
    EXPECT_EQ(high.selection_multiplier, config.max_multiplier);
}

TEST(EvolutionPressureSystem, MovementCostReducesEcologicalReturn) {
    entt::registry registry;
    const entt::entity efficient = make_creature(registry, 40.0, 8, 80.0);
    const entt::entity wasteful = make_creature(registry, 40.0, 8, 80.0);
    registry.get<EcologicalFitnessLedgerComponent>(wasteful).movement_cost = 60.0;

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Shadow;
    config.alpha = 1.0;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 0.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);

    const auto& efficient_ledger = registry.get<EcologicalFitnessLedgerComponent>(efficient);
    const auto& wasteful_ledger = registry.get<EcologicalFitnessLedgerComponent>(wasteful);
    EXPECT_GT(efficient_ledger.ecological_score, wasteful_ledger.ecological_score);
    EXPECT_GT(efficient_ledger.selection_multiplier, wasteful_ledger.selection_multiplier);
}

TEST(EvolutionPressureSystem, CommonNichePenaltyRewardsViableUnderusedResources) {
    entt::registry registry;
    const entt::entity rare = make_creature(registry, 40.0, 8, 60.0);
    auto& rare_ledger = registry.get<EcologicalFitnessLedgerComponent>(rare);
    rare_ledger.net_resource_energy.fill(0.0);
    rare_ledger.net_resource_energy[static_cast<std::size_t>(EcologyResourceBucket::ToxicFern)] = 60.0;

    std::vector<entt::entity> common_entities;
    common_entities.reserve(8);
    for (int i = 0; i < 8; ++i) {
        common_entities.push_back(make_creature(registry, 40.0, 8, 60.0));
    }

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Shadow;
    config.common_niche_penalty = 0.35;
    config.rarity_beta = 0.0;
    config.alpha = 1.0;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 0.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);

    const auto& rare_after = registry.get<EcologicalFitnessLedgerComponent>(rare);
    const auto& common_after = registry.get<EcologicalFitnessLedgerComponent>(common_entities.front());
    EXPECT_GT(rare_after.ecological_score, common_after.ecological_score);
    EXPECT_GT(rare_after.selection_multiplier, common_after.selection_multiplier);
}

TEST(EvolutionPressureSystem, LogitBiasIsMonotonicAndRatioClamped) {
    const double base = 0.2;
    const double up = apply_selection_bias(base, 1.0);
    const double down = apply_selection_bias(base, -1.0);
    EXPECT_GT(up, base);
    EXPECT_LT(down, base);

    const double clamped_up = clamp_selection_ratio(base, up, 0.65, 1.45);
    const double clamped_down = clamp_selection_ratio(base, down, 0.65, 1.45);
    EXPECT_LE(clamped_up / base, 1.45 + 1e-12);
    EXPECT_GE(clamped_down / base, 0.65 - 1e-12);
}

TEST(EvolutionPressureSystem, OffspringSurvivalCreditAppliesOnceAndDecays) {
    entt::registry registry;
    const entt::entity parent = make_creature(registry, 50.0, 10, 30.0);
    registry.emplace<LineageComponent>(parent, LineageComponent{.lineage_id = 7, .genome_id = 77});

    const entt::entity child = make_creature(registry, 25.0, 0, 0.0);
    registry.emplace<ParentageComponent>(
        child,
        ParentageComponent{.parent_a = parent, .parent_lineage_a = 7, .birth_time = 0.0});

    EcologicalSelectionConfig config;
    config.mode = EcologicalSelectionMode::Shadow;
    config.offspring_credit_age_s = 20.0;
    config.offspring_credit_decay_per_second = 0.5;
    EvolutionPressureSystem system(config);
    SimulationWorld world{registry};
    SimulationContext context(registry, 0.0, 25.0, 0, FramePhase::Accounting, nullptr, &world);

    system.tick(context);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(parent).offspring_survival_credit, 1.0);

    system.tick(context);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(parent).offspring_survival_credit, 1.0);

    SimulationContext decay_context(registry, 1.0, 26.0, 1, FramePhase::Accounting, nullptr, &world);
    system.tick(decay_context);
    EXPECT_DOUBLE_EQ(registry.get<EcologicalFitnessLedgerComponent>(parent).offspring_survival_credit, 0.5);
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
