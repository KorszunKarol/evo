#include <unordered_set>
#include "evolution/sim/components/core.h"
#include <vector>

#include <gtest/gtest.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/action_observation.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/telemetry_system.h"

namespace evolution::sim {
namespace {

DeathObservation DeathAt(std::uint64_t tick) {
    return DeathObservation{.tick = tick, .id = tick + 100, .cause = DeathCause::STARVATION};
}

TEST(DeathObservationRing, CopiesDeathsAfterTickOldestFirst) {
    DeathObservationRing ring;
    for (std::uint64_t tick = 1; tick <= 5; ++tick) ring.record(DeathAt(tick));
    std::vector<DeathObservation> out;
    ring.copy_after(2, out);
    ASSERT_EQ(out.size(), 3U);
    EXPECT_EQ(out[0].tick, 3U);
    EXPECT_EQ(out[2].tick, 5U);
    EXPECT_EQ(ring.total_recorded(), 5U);
}

TEST(DeathObservationRing, WrapKeepsNewestCapacityEntries) {
    DeathObservationRing ring;
    const std::uint64_t total = DeathObservationRing::kCapacity + 10;
    for (std::uint64_t tick = 1; tick <= total; ++tick) ring.record(DeathAt(tick));
    std::vector<DeathObservation> out;
    ring.copy_after(0, out);
    ASSERT_EQ(out.size(), DeathObservationRing::kCapacity);
    EXPECT_EQ(out.front().tick, 11U);
    EXPECT_EQ(out.back().tick, total);
}

// Product world: grazing commits record a real plant target, and every death is
// captured with the dead creature's stable id before it is destroyed.
TEST(ActionObservation, ProductWorldRecordsCommittedFeedsAndDeaths) {
    const auto resolved = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"});
    SimulationConfig runtime{};
    runtime.jobs.serial_mode = true;
    SimulationApp app(runtime);
    evolution::genetics::GenomeStorage genomes;
    setup_scenario(app, genomes, resolved.scenario);
    auto& registry = app.registry();

    std::unordered_set<EntityStableId> alive_before;
    const auto ticks = static_cast<std::uint64_t>(240.0 / app.fixed_dt());
    std::size_t observed_feeds = 0;
    while (app.tick_count() < ticks) {
        alive_before.clear();
        for (auto e : registry.view<GenomeHandleComponent, EntityStableIdComponent>()) {
            alive_before.insert(registry.get<EntityStableIdComponent>(e).id);
        }
        // Systems stamp observations with the tick being executed; tick_count() advances after it.
        const std::uint64_t executed_tick = app.tick_count();
        app.tick();
        for (auto e : registry.view<ActionObservationComponent>()) {
            const auto& o = registry.get<ActionObservationComponent>(e);
            if (o.last_feed_tick != executed_tick) continue;
            EXPECT_NE(o.last_feed_target, 0U);
            ++observed_feeds;
        }
    }
    EXPECT_GT(observed_feeds, 0U);

    std::vector<DeathObservation> deaths;
    app.world().death_observations().copy_after(0, deaths);
    ASSERT_FALSE(deaths.empty());
    std::unordered_set<EntityStableId> alive_now;
    for (auto e : registry.view<GenomeHandleComponent, EntityStableIdComponent>()) {
        alive_now.insert(registry.get<EntityStableIdComponent>(e).id);
    }
    for (const auto& death : deaths) {
        EXPECT_NE(death.id, 0U);
        EXPECT_EQ(alive_now.count(death.id), 0U) << "recorded death is still alive";
        EXPECT_GT(death.body_length, 0.0F);
    }
}

}  // namespace
}  // namespace evolution::sim
