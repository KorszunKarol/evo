#include <cstdint>
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"

#include <gtest/gtest.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/population_monitor.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/species_index_system.h"
#include "evolution/sim/scenario.h"
#include "test_fixtures.h"

using namespace evolution::sim;

TEST(SpeciesIndexCadence, RunsOnlyWhenIntervalElapses) {
    evolution::genetics::GenomeStorage storage;
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        (void)storage.create_random(seed);
    }

    evolution::genetics::ReproConfig config{};
    SpeciesIndexSystem system(storage, config, 10, 3.0, 2.0, false);
    entt::registry registry;

    SimulationContext ctx0(registry, 0.5, 0.0);
    system.tick(ctx0);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx1(registry, 0.5, 0.5);
    system.tick(ctx1);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx2(registry, 0.5, 1.0);
    system.tick(ctx2);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx3(registry, 0.5, 1.5);
    system.tick(ctx3);
    EXPECT_GT(system.species_count(), 0u);
}

TEST(SpeciesIndexCadence, AmortizedPassPublishesOnlyWhenComplete) {
    evolution::genetics::GenomeStorage storage;
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        (void)storage.create_random(seed);
    }

    evolution::genetics::ReproConfig config{};
    SpeciesIndexSystem system(storage, config, 10, 3.0, 0.0, false, 3);
    entt::registry registry;

    SimulationContext ctx0(registry, 1.0 / 60.0, 0.0);
    system.tick(ctx0);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx1(registry, 1.0 / 60.0, 1.0 / 60.0);
    system.tick(ctx1);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx2(registry, 1.0 / 60.0, 2.0 / 60.0);
    system.tick(ctx2);
    EXPECT_EQ(system.species_count(), 0u);

    SimulationContext ctx3(registry, 1.0 / 60.0, 3.0 / 60.0);
    system.tick(ctx3);
    EXPECT_GT(system.species_count(), 0u);
}

TEST(ScenarioScaling, StartingEnergyFractionAffectsInitialPopulationEnergy) {
    auto mean_creature_energy = [](SimulationApp& app) {
        auto& registry = app.registry();
        auto view = registry.view<MetabolismComponent, GenomeHandleComponent>();
        double energy_sum = 0.0;
        std::size_t count = 0;
        for (auto entity : view) {
            energy_sum += view.get<MetabolismComponent>(entity).energy;
            ++count;
        }
        return (count > 0) ? (energy_sum / static_cast<double>(count)) : 0.0;
    };

    evolution::genetics::GenomeStorage low_storage;
    SimulationApp low_app;
    auto low_scenario = make_benchmark_scenario();
    low_scenario.initial_population = 8;
    low_scenario.environment.plants.initial_count = 16;
    low_scenario.starting_energy_fraction = 0.5;
    setup_scenario(low_app, low_storage, low_scenario);

    evolution::genetics::GenomeStorage high_storage;
    SimulationApp high_app;
    auto high_scenario = make_benchmark_scenario();
    high_scenario.initial_population = 8;
    high_scenario.environment.plants.initial_count = 16;
    high_scenario.starting_energy_fraction = 1.0;
    setup_scenario(high_app, high_storage, high_scenario);

    EXPECT_LT(mean_creature_energy(low_app), mean_creature_energy(high_app));
}
