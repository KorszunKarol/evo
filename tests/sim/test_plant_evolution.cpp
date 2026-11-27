#include <cmath>
#include <cstring>

#include <gtest/gtest.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components/plant.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/energy_economy.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/plant_genetics.h"
#include "evolution/sim/environment/plant_structure.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/scenario_resolution.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

TEST(PlantGenetics, FoundersReproduceTheirGrowthFormExactly) {
    const PlantSpeciesRegistry forms;
    const PlantEvolutionConfig config{};
    for (std::size_t id = 0; id < forms.count(); ++id) {
        const PlantSpecies& form = forms.get(static_cast<std::uint8_t>(id));
        const PlantGenome genome = founder_plant_genome(form, 7U);
        const PlantTraitsComponent traits = derive_plant_traits(form, genome, config);
        EXPECT_EQ(std::memcmp(&traits.ecology, &form.traits, sizeof(PlantSpeciesTraits)), 0) << "form " << id;
        EXPECT_EQ(traits.growth_multiplier, 1.0);
        EXPECT_EQ(traits.nitrogen_per_energy_multiplier, 1.0);
        EXPECT_EQ(traits.fruit_investment, 0.0);
        const PlantSeedParams own = plant_seed_params(form, genome);
        const PlantSeedParams base = plant_seed_params(form);
        EXPECT_EQ(own.seed_cost, base.seed_cost);
        EXPECT_EQ(own.seed_radius, base.seed_radius);
        EXPECT_EQ(own.establish_probability, base.establish_probability);
        EXPECT_EQ(plant_seed_interval(form, genome), form.seed_interval);
    }
}

TEST(PlantGenetics, MutationIsDeterministicBoundedAndCountsGenerations) {
    const PlantSpeciesRegistry forms;
    PlantEvolutionConfig config{};
    config.mutation_probability = 1.0;
    config.mutation_scale = 0.5;
    const PlantGenome founder = founder_plant_genome(forms.get(0), 1U);
    for (std::uint64_t seed = 1; seed <= 500; ++seed) {
        const PlantGenome a = mutate_plant_genome(founder, config, seed);
        const PlantGenome b = mutate_plant_genome(founder, config, seed);
        EXPECT_EQ(std::memcmp(&a, &b, sizeof(PlantGenome)), 0);
        EXPECT_EQ(a.generation, founder.generation + 1U);
        EXPECT_EQ(a.lineage, founder.lineage);
        EXPECT_GE(a.toxicity, 0.0); EXPECT_LE(a.toxicity, 1.5);
        EXPECT_GE(a.thorn_damage, 0.0); EXPECT_LE(a.thorn_damage, 1.5);
        EXPECT_GE(a.digestibility, 0.2); EXPECT_LE(a.digestibility, 1.5);
        EXPECT_GE(a.height, 0.05); EXPECT_LE(a.height, 3.0);
        EXPECT_GE(a.fruit_investment, 0.0); EXPECT_LE(a.fruit_investment, 0.6);
        EXPECT_GE(a.seed_provision, 0.25); EXPECT_LE(a.seed_provision, 4.0);
    }
    config.mutation_probability = 0.0;
    const PlantGenome unchanged = mutate_plant_genome(founder, config, 99U);
    EXPECT_EQ(unchanged.toxicity, founder.toxicity);
    EXPECT_EQ(unchanged.seed_provision, founder.seed_provision);
}

TEST(PlantGenetics, EveryFounderLiesInsideTheGeneRanges) {
    const PlantSpeciesRegistry forms;
    PlantEvolutionConfig config{};
    config.mutation_probability = 1.0;
    config.mutation_scale = 0.0;  // Mutation draws but moves nothing: only clipping could change a gene.
    for (std::size_t id = 0; id < forms.count(); ++id) {
        const PlantGenome founder = founder_plant_genome(forms.get(static_cast<std::uint8_t>(id)), 1U);
        const PlantGenome child = mutate_plant_genome(founder, config, 42U);
        EXPECT_EQ(child.toxicity, founder.toxicity) << id;
        EXPECT_EQ(child.thorn_damage, founder.thorn_damage) << id;
        EXPECT_EQ(child.hardness, founder.hardness) << id;
        EXPECT_EQ(child.digestibility, founder.digestibility) << id;
        EXPECT_EQ(child.height, founder.height) << id;
        EXPECT_EQ(child.water_affinity, founder.water_affinity) << id;
    }
}

TEST(PlantGenetics, DefenceAndStatureCostGrowthAndToxinsCostNitrogen) {
    const PlantSpeciesRegistry forms;
    const PlantEvolutionConfig config{};
    const PlantSpecies& form = forms.get(0);
    PlantGenome defended = founder_plant_genome(form, 1U);
    defended.toxicity = std::min(1.0, defended.toxicity + 0.5);
    defended.thorn_damage = std::min(1.5, defended.thorn_damage + 0.3);
    const auto defended_traits = derive_plant_traits(form, defended, config);
    EXPECT_LT(defended_traits.growth_multiplier, 1.0);
    EXPECT_GT(defended_traits.nitrogen_per_energy_multiplier, 1.0);
    PlantGenome tall = founder_plant_genome(form, 1U);
    tall.height *= 2.0;
    EXPECT_LT(derive_plant_traits(form, tall, config).growth_multiplier, 1.0);
}

TEST(PlantGenetics, SeedProvisionTradesNumberForSize) {
    const PlantSpeciesRegistry forms;
    const PlantSpecies& form = forms.get(0);
    PlantGenome big = founder_plant_genome(form, 1U);
    big.seed_provision = 4.0;
    const PlantSeedParams base = plant_seed_params(form);
    const PlantSeedParams own = plant_seed_params(form, big);
    EXPECT_DOUBLE_EQ(own.seed_cost, base.seed_cost * 4.0);
    EXPECT_DOUBLE_EQ(plant_seed_interval(form, big), form.seed_interval * 4.0);
    EXPECT_DOUBLE_EQ(own.seed_radius, base.seed_radius * 0.5);
    EXPECT_GE(own.establish_probability, base.establish_probability);
    EXPECT_GE(own.seed_min_energy, own.seed_cost);
}

// Every plant fruits and every seed survives the gut: seeds must travel inside eaters, some must
// germinate as new plants, and energy and nitrogen ledgers must stay closed every tick.
TEST(PlantEvolutionWorld, FruitSeedsTravelThroughGutsAndGerminateWithClosedLedgers) {
    auto scenario = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"}).scenario;
    scenario.flora_v3_enabled = false;  // V1 plant genetics, eaten by V1 bodies.
    scenario.biomechanics_v2_enabled = false;
    scenario.brain_contract = BrainContractVersion::SemanticV0;
    scenario.telemetry.enabled = false;
    scenario.telemetry.profile = TelemetryProfile::Off;
    scenario.plant_evolution.gut_transit_s = 2.0;
    scenario.plant_evolution.gut_survival_base = 1.0;
    scenario.plant_evolution.coat_germination_penalty = 0.0;
    evolution::genetics::GenomeStorage genomes;
    SimulationConfig config;
    config.jobs.worker_count = 1;
    SimulationApp app(config);
    setup_scenario(app, genomes, scenario);

    auto& registry = app.registry();
    std::size_t fruiting = 0;
    for (auto [entity, plant, genome, traits] :
         registry.view<PlantComponent, PlantGenome, PlantTraitsComponent>().each()) {
        genome.fruit_investment = 0.5;
        traits.fruit_investment = 0.5;
        traits.fruit_energy = 0.6 * plant.energy;
        ++fruiting;
    }
    ASSERT_GT(fruiting, 100U);

    std::size_t max_packets = 0;
    double worst_energy_closure = 0.0;
    double worst_nitrogen_closure = 0.0;
    for (int tick = 0; tick < 1800; ++tick) {
        app.tick();
        std::size_t packets = 0;
        for (auto [entity, gut] : registry.view<GutSeedComponent>().each()) packets += gut.count;
        max_packets = std::max(max_packets, packets);
        if (const auto* frame = app.world().energy_economy().frame()) {
            worst_energy_closure = std::max(worst_energy_closure, std::abs(frame->closure_error));
            worst_nitrogen_closure = std::max(worst_nitrogen_closure, std::abs(frame->nitrogen_closure_error));
        }
    }
    std::size_t dispersed = 0;  // Gut seeds carry a mutated genome with fruit investment kept near 0.5.
    for (auto [entity, genome] : registry.view<PlantGenome>().each()) {
        dispersed += genome.generation >= 1U && genome.fruit_investment > 0.0 ? 1U : 0U;
    }
    EXPECT_GT(max_packets, 0U) << "no seeds were carried in guts";
    EXPECT_GT(dispersed, 0U) << "no fruit-lineage plants established";
    EXPECT_LT(worst_energy_closure, 1e-6);
    EXPECT_LT(worst_nitrogen_closure, 1e-3);
}

TEST(ExperimentSwitches, FounderCarnivoreCountIsExact) {
    for (const int wanted : {0, 3, 12}) {
        auto scenario = resolve_scenario(ScenarioRequest{.scenario_name = "product_viewer"}).scenario;
        scenario.telemetry.enabled = false;
        scenario.telemetry.profile = TelemetryProfile::Off;
        scenario.founder_carnivores = wanted;
        evolution::genetics::GenomeStorage genomes;
        SimulationConfig config;
        config.jobs.worker_count = 1;
        SimulationApp app(config);
        setup_scenario(app, genomes, scenario);
        std::size_t carnivores = 0;
        for (auto [entity, diet] : app.registry().view<DietComponent>().each()) {
            carnivores += diet.type == DietType::Carnivore ? 1U : 0U;
        }
        EXPECT_EQ(carnivores, static_cast<std::size_t>(wanted));
    }
}
