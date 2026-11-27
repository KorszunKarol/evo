#include "test_fixtures.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/ecology.h"

#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/soil_system.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/physics/simple_backend.h"
#include "evolution/sim/physics_system.h"
#include "evolution/sim/stats_system.h"

using namespace evolution::sim::test;
using namespace evolution::sim;
using namespace evolution::genetics;

namespace {

void register_pipeline_baseline(Scheduler& scheduler) {
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<SoilSystem>());
    scheduler.add_system(Scheduler::SystemStage::RefreshDerivedState,
                         std::make_unique<DerivedStateRefreshSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<FeedingSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
}

void register_world_accounting(Scheduler& scheduler) {
    scheduler.add_system(Scheduler::SystemStage::WorldUpdate, std::make_unique<SoilSystem>());
    scheduler.add_system(Scheduler::SystemStage::ResolveEcology, std::make_unique<MetabolismSystem>());
}

}  // namespace

TEST(IntegrationSystemOrdering, DeterministicRun) {
    SimulationFixture fixture1, fixture2;

    // Set up identical environments
    auto config1 = create_test_env_config(2025);
    auto config2 = create_test_env_config(2025);
    initialize_environment(fixture1.app().registry(), fixture1.app().world(), config1);
    initialize_environment(fixture2.app().registry(), fixture2.app().world(), config2);

    // Spawn identical entities
    const GenomeId genome_id1 = fixture1.create_test_genome(12345);
    const GenomeId genome_id2 = fixture2.create_test_genome(12345);

    (void)fixture1.spawn_herbivore(Vec3{10, 0, 10}, genome_id1);
    (void)fixture2.spawn_herbivore(Vec3{10, 0, 10}, genome_id2);

    // Register systems in same order
    register_pipeline_baseline(fixture1.app().scheduler());
    register_pipeline_baseline(fixture2.app().scheduler());

    // Run same number of steps
    fixture1.run_steps(100);
    fixture2.run_steps(100);

    // Take snapshots
    const auto snap1 = fixture1.take_snapshot();
    const auto snap2 = fixture2.take_snapshot();

    EXPECT_EQ(snap1.entity_count, snap2.entity_count);
    EXPECT_EQ(snap1.plant_count, snap2.plant_count);
    EXPECT_EQ(snap1.herbivore_count, snap2.herbivore_count);
    EXPECT_NEAR(snap1.total_biomass, snap2.total_biomass, 1e-3);
    EXPECT_EQ(snap1.state_hash, snap2.state_hash) << "State should be identical";
}

TEST(IntegrationSystemOrdering, MultipleRunsDeterministic) {
    SimulationFixture fixture;
    auto config = create_test_env_config(2025);
    initialize_environment(fixture.app().registry(), fixture.app().world(), config);

    register_world_accounting(fixture.app().scheduler());

    // Run first batch
    fixture.run_steps(50);
    const auto snap1 = fixture.take_snapshot();

    // Reset and run again
    SimulationFixture fixture2;
    initialize_environment(fixture2.app().registry(), fixture2.app().world(), config);
    register_world_accounting(fixture2.app().scheduler());

    fixture2.run_steps(50);
    const auto snap2 = fixture2.take_snapshot();

    EXPECT_EQ(snap1.state_hash, snap2.state_hash) << "Multiple runs should be deterministic";
}
