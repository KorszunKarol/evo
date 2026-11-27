#include <algorithm>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/ecology.h"
#include <cmath>
#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "evolution/genetics/genome_storage.h"
#include "evolution/genetics/phenotype_builder.h"
#include "evolution/sim/energy_accounting_system.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/evolution_tuning.h"
#include "evolution/sim/frame_command_buffer.h"
#include "evolution/sim/lifecycle_update_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/scenario_resolution.h"

namespace evolution::sim {

TEST(EnergyEconomy, CapturesAuthoritativeStoredEnergyCompartments) {
    entt::registry registry;
    const entt::entity creature = registry.create();
    registry.emplace<MetabolismComponent>(
        creature, MetabolismComponent{.energy = 42.0, .max_energy = 100.0});
    DigestionComponent digestion{};
    digestion.substrate_by_plant_species[0] = 3.0;
    digestion.substrate_by_plant_species[4] = 2.0;
    registry.emplace<DigestionComponent>(creature, digestion);

    const EnergyStockSnapshot stocks = capture_legacy_energy_stocks(registry);
    EXPECT_DOUBLE_EQ(stocks.creature_metabolic, 42.0);
    EXPECT_DOUBLE_EQ(stocks.creature_gut_substrate, 5.0);
    EXPECT_DOUBLE_EQ(stocks.plant_stored, 0.0);
    EXPECT_DOUBLE_EQ(stocks.total_stored(), 47.0);
    EXPECT_EQ(stocks.creature_count, 1U);
    EXPECT_EQ(stocks.plant_count, 0U);
}

TEST(EnergyEconomy, ShadowLedgerReportsTrackedDeltaAndClosureError) {
    EnergyEconomyState state;
    state.begin_tick(7, EnergyStockSnapshot{
                            .creature_metabolic = 40.0,
                            .plant_stored = 10.0,
                        });
    state.record_storage_effect(EnergyFlowKind::ExternalInput, 3.0);
    state.record_storage_effect(EnergyFlowKind::MetabolicDissipation, -2.0);
    state.finalize_tick(EnergyStockSnapshot{
        .creature_metabolic = 39.0,
        .plant_stored = 12.0,
    });

    const EnergyAccountingFrame* frame = state.frame();
    ASSERT_NE(frame, nullptr);
    ASSERT_TRUE(frame->finalized);
    EXPECT_EQ(frame->tick, 7U);
    EXPECT_DOUBLE_EQ(frame->observed_storage_delta, 1.0);
    EXPECT_DOUBLE_EQ(frame->tracked_storage_delta, 1.0);
    EXPECT_DOUBLE_EQ(frame->closure_error, 0.0);
}

TEST(EnergyEconomy, ActiveEconomyCreatesAuditFrames) {
    EnergyEconomyState state;
    state.begin_tick(1, EnergyStockSnapshot{.creature_metabolic = 10.0});
    ASSERT_NE(state.frame(), nullptr);
    EXPECT_EQ(state.frame()->tick, 1U);
}

TEST(EnergyEconomy, V2FeedingExperienceAccumulatesSmallRawBites) {
    FeedingExperienceComponent experience{};

    EXPECT_EQ(experience.record_ingested_energy(
                  0.03, 0.05, 10, ActionSource::Brain),
              0U);
    EXPECT_EQ(experience.successful_feeds, 0U);
    EXPECT_EQ(experience.record_ingested_energy(
                  0.03, 0.05, 11, ActionSource::Brain),
              1U);
    EXPECT_EQ(experience.successful_feeds, 1U);
    EXPECT_EQ(experience.brain_attributed_successful_feeds, 1U);
    EXPECT_EQ(experience.recent_successful_feeds(11, 1), 1U);
    EXPECT_EQ(experience.recent_brain_attributed_successful_feeds(11, 1), 1U);
    EXPECT_NEAR(experience.successful_feed_energy_progress, 0.01, 1e-12);
    EXPECT_NEAR(experience.brain_successful_feed_energy_progress, 0.01, 1e-12);
}

TEST(EnergyEconomy, FeedingExperienceBoundsRecentHistoryForLargeIngestion) {
    FeedingExperienceComponent experience{};

    EXPECT_EQ(experience.record_ingested_energy(
                  1000.0, 1.0, 42, ActionSource::Brain),
              1000U);
    EXPECT_EQ(experience.successful_feeds, 1000U);
    EXPECT_EQ(experience.brain_attributed_successful_feeds, 1000U);
    EXPECT_EQ(experience.recent_successful_feeds(42, 1),
              FeedingExperienceComponent::kRecentSuccessfulFeedCapacity);
    EXPECT_EQ(experience.recent_brain_attributed_successful_feeds(42, 1),
              FeedingExperienceComponent::kRecentSuccessfulFeedCapacity);
}

TEST(EnergyEconomy, ZeroProductionWithDemandStartsAndCompletesMeasuredRecovery) {
    EnergyEconomyState state;
    state.begin_tick(0, EnergyStockSnapshot{.plant_stored = 10.0});
    state.record_consumer_demand(1.0);
    state.finalize_tick(EnergyStockSnapshot{.plant_stored = 8.0});
    ASSERT_TRUE(state.frame()->resource_recovery_active);

    for (std::uint64_t tick = 1; tick <= 60; ++tick) {
        state.begin_tick(tick, EnergyStockSnapshot{.plant_stored = 10.0});
        state.record_primary_production(2.0, 0.0);
        state.record_consumer_demand(1.0);
        state.finalize_tick(EnergyStockSnapshot{.plant_stored = 10.0});
    }
    EXPECT_FALSE(state.frame()->resource_recovery_active);
    EXPECT_DOUBLE_EQ(state.frame()->resource_recovery_ticks, 61.0);
}

}  // namespace evolution::sim

namespace evolution::sim {

TEST(EnergyEconomy, DiseaseDissipationClosesEnergyWithoutChangingNitrogen) {
    EnergyEconomyState state;
    const NitrogenStockSnapshot nitrogen{.soil_mineral = 3.0, .creature_gut = 0.5};
    state.begin_tick(1, EnergyStockSnapshot{.creature_metabolic = 10.0}, nitrogen);
    state.record_storage_effect(EnergyFlowKind::DiseaseDissipation, -2.5);
    state.finalize_tick(EnergyStockSnapshot{.creature_metabolic = 7.5}, nitrogen);
    ASSERT_NE(state.frame(), nullptr);
    EXPECT_DOUBLE_EQ(state.frame()->closure_error, 0.0);
    EXPECT_DOUBLE_EQ(state.frame()->nitrogen_closure_error, 0.0);
    EXPECT_DOUBLE_EQ(state.frame()->metabolic_movement_expenditure, 2.5);
    EXPECT_DOUBLE_EQ(state.frame()->tracked_storage_effects[
                         static_cast<std::size_t>(EnergyFlowKind::DiseaseDissipation)], -2.5);
}

}  // namespace evolution::sim

namespace evolution::sim {
}  // namespace evolution::sim
