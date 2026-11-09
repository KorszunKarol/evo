#include <algorithm>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"
#include <array>
#include <cmath>

#include <gtest/gtest.h>

#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/ecology.h"
#include "evolution/sim/environment/feeding_system.h"

#include "../test_fixtures.h"

using namespace evolution::sim;
using evolution::sim::test::SimulationFixture;

namespace {

EcologicalTraitComponent Grazer() {
    return EcologicalTraitComponent{
        .reach = 0.75,
        .bite_force = 0.45,
        .gut_efficiency = 1.28,
        .detox_capacity = 0.05,
        .armor = 0.1,
        .water_mobility = 0.08,
        .movement_efficiency = 1.35,
        .sensory_acuity = 0.85,
        .niche_width = 1.1,
        .resource_specialization = -0.65,
    };
}

EcologicalTraitComponent DetoxSpecialist() {
    return EcologicalTraitComponent{
        .reach = 0.85,
        .bite_force = 0.55,
        .gut_efficiency = 0.95,
        .detox_capacity = 1.55,
        .armor = 0.15,
        .water_mobility = 0.1,
        .movement_efficiency = 0.95,
        .sensory_acuity = 0.95,
        .niche_width = 0.8,
        .resource_specialization = 0.75,
    };
}

EcologicalTraitComponent Browser() {
    return EcologicalTraitComponent{
        .reach = 2.15,
        .bite_force = 0.75,
        .gut_efficiency = 0.9,
        .detox_capacity = 0.15,
        .armor = 0.15,
        .water_mobility = 0.05,
        .movement_efficiency = 0.85,
        .sensory_acuity = 1.0,
        .niche_width = 0.75,
        .resource_specialization = -0.15,
    };
}

EcologicalTraitComponent ShorelineSpecialist() {
    return EcologicalTraitComponent{
        .reach = 0.9,
        .bite_force = 0.55,
        .gut_efficiency = 1.0,
        .detox_capacity = 0.2,
        .armor = 0.12,
        .water_mobility = 1.45,
        .movement_efficiency = 1.05,
        .sensory_acuity = 0.95,
        .niche_width = 0.75,
        .resource_specialization = -0.05,
    };
}

EcologicalTraitComponent ArmoredHardPlantEater() {
    return EcologicalTraitComponent{
        .reach = 0.95,
        .bite_force = 1.9,
        .gut_efficiency = 0.82,
        .detox_capacity = 0.1,
        .armor = 1.15,
        .water_mobility = 0.02,
        .movement_efficiency = 0.55,
        .sensory_acuity = 0.8,
        .niche_width = 0.65,
        .resource_specialization = 0.90,
    };
}

double NetGain(const EcologicalTraitComponent& creature, const PlantSpecies& plant) {
    return compute_v2_trait_mediated_feeding(creature, plant.traits, 10.0, 10.0, 1.0).net_gain;
}

void RefreshSpatial(SimulationFixture& fixture) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(fixture.app().registry(),
                              1.0 / 60.0,
                              0.0,
                              0,
                              FramePhase::RefreshDerivedState,
                              nullptr,
                              &fixture.app().world());
    refresh.tick(context);
}

double FeedOnce(SimulationFixture& fixture, entt::entity eater) {
    auto& registry = fixture.app().registry();
    auto& digestion = registry.get<DigestionComponent>(eater);
    const double before = digestion.total_substrate();
    RefreshSpatial(fixture);
    FeedingSystem feeding(FeedingSystem::Tuning{.enable_debug = false});
    SimulationContext context(registry,
                              1.0,
                              0.0,
                              0,
                              FramePhase::ResolveEcology,
                              nullptr,
                              &fixture.app().world());
    feeding.tick(context);
    return digestion.total_substrate() - before;
}

void DisableBrainControl(SimulationFixture& fixture, entt::entity entity) {
    auto& registry = fixture.app().registry();
    if (registry.all_of<BrainComponent>(entity)) {
        registry.remove<BrainComponent>(entity);
    }
    registry.get<FeedingIntent>(entity).request_eat = true;
}

class NicheEcologyFixture : public SimulationFixture {
public:
    void Initialize() { SetUp(); }
};

}  // namespace

TEST(NicheEcologyTraits, RegistryDefaultsAreDeterministicAndDiverse) {
    PlantSpeciesRegistry a;
    PlantSpeciesRegistry b;
    ASSERT_EQ(a.count(), 8u);
    ASSERT_EQ(b.count(), 8u);

    bool saw_toxic = false;
    bool saw_hard = false;
    bool saw_aquatic = false;
    bool saw_thorns = false;
    for (std::uint8_t id = 0; id < a.count(); ++id) {
        const auto& ta = a.get(id).traits;
        const auto& tb = b.get(id).traits;
        EXPECT_DOUBLE_EQ(ta.energy_density, tb.energy_density);
        EXPECT_DOUBLE_EQ(ta.digestibility, tb.digestibility);
        EXPECT_DOUBLE_EQ(ta.hardness, tb.hardness);
        EXPECT_DOUBLE_EQ(ta.toxicity, tb.toxicity);
        EXPECT_DOUBLE_EQ(ta.water_affinity, tb.water_affinity);
        saw_toxic = saw_toxic || ta.toxicity > 0.5;
        saw_hard = saw_hard || ta.hardness > 1.0;
        saw_aquatic = saw_aquatic || ta.water_affinity > 0.8;
        saw_thorns = saw_thorns || ta.thorn_damage > 0.5;
    }

    EXPECT_TRUE(saw_toxic);
    EXPECT_TRUE(saw_hard);
    EXPECT_TRUE(saw_aquatic);
    EXPECT_TRUE(saw_thorns);
}

TEST(NicheEcologyTraits, TraitEffectsMoveFeedingInExpectedDirections) {
    PlantSpeciesRegistry registry;

    auto low_detox = Grazer();
    auto high_detox = low_detox;
    high_detox.detox_capacity = 1.5;
    const auto toxic_low = compute_v2_trait_mediated_feeding(low_detox, registry.get(6).traits, 10.0, 10.0, 1.0);
    const auto toxic_high = compute_v2_trait_mediated_feeding(high_detox, registry.get(6).traits, 10.0, 10.0, 1.0);
    EXPECT_GT(toxic_high.net_gain, toxic_low.net_gain);
    EXPECT_LT(toxic_high.toxin_damage, toxic_low.toxin_damage);

    auto low_reach = Grazer();
    auto high_reach = low_reach;
    high_reach.reach = 2.2;
    EXPECT_GT(compute_v2_trait_mediated_feeding(high_reach, registry.get(3).traits, 100.0, 10.0, 1.0).net_gain,
              compute_v2_trait_mediated_feeding(low_reach, registry.get(3).traits, 100.0, 10.0, 1.0).net_gain);

    auto low_bite = Grazer();
    auto high_bite = low_bite;
    high_bite.bite_force = 1.8;
    EXPECT_GT(NetGain(high_bite, registry.get(5)), NetGain(low_bite, registry.get(5)));

    auto low_armor = Grazer();
    auto high_armor = low_armor;
    high_armor.armor = 1.2;
    const auto thorn_low = compute_v2_trait_mediated_feeding(low_armor, registry.get(7).traits, 10.0, 10.0, 1.0);
    const auto thorn_high = compute_v2_trait_mediated_feeding(high_armor, registry.get(7).traits, 10.0, 10.0, 1.0);
    EXPECT_LT(thorn_high.thorn_damage, thorn_low.thorn_damage);

    auto low_water = Grazer();
    auto high_water = low_water;
    high_water.water_mobility = 1.4;
    EXPECT_GT(compute_access_score(high_water, registry.get(2).traits),
              compute_access_score(low_water, registry.get(2).traits));
}

TEST(NicheEcologyTraits, ThornExposureScalesWithHarvestedEnergy) {
    PlantSpeciesRegistry registry;
    const auto grazer = Grazer();
    const auto& thorns = registry.get(7).traits;

    const auto full_bite =
        compute_v2_trait_mediated_feeding(grazer, thorns, 100.0, 12.0, 1.0);
    const auto half_bite =
        compute_v2_trait_mediated_feeding(grazer, thorns, 100.0, 6.0, 1.0);
    EXPECT_NEAR(full_bite.thorn_damage,
                2.0 * half_bite.thorn_damage,
                1e-12);

    const auto full_bite_v2 =
        compute_v2_trait_mediated_feeding(grazer, thorns, 100.0, 12.0, 1.0);
    const auto half_bite_v2 =
        compute_v2_trait_mediated_feeding(grazer, thorns, 100.0, 6.0, 1.0);
    EXPECT_NEAR(full_bite_v2.thorn_damage,
                2.0 * half_bite_v2.thorn_damage,
                1e-12);
}

TEST(NicheEcologyTraits, NoSyntheticCreatureDominatesEveryResource) {
    PlantSpeciesRegistry registry;
    const std::array<EcologicalTraitComponent, 5> profiles{
        Grazer(),
        DetoxSpecialist(),
        Browser(),
        ShorelineSpecialist(),
        ArmoredHardPlantEater(),
    };
    const std::array<std::uint8_t, 6> resources{0, 2, 3, 5, 6, 7};
    std::array<int, profiles.size()> wins{};

    for (const std::uint8_t species_id : resources) {
        int best = 0;
        double best_gain = -1.0;
        for (std::size_t i = 0; i < profiles.size(); ++i) {
            const double gain = NetGain(profiles[i], registry.get(species_id));
            if (gain > best_gain) {
                best_gain = gain;
                best = static_cast<int>(i);
            }
        }
        ++wins[static_cast<std::size_t>(best)];
    }

    const auto max_wins = *std::max_element(wins.begin(), wins.end());
    EXPECT_LT(max_wins, static_cast<int>(resources.size()));
}

TEST(NicheEcologyTraits, SpecialistGeneralistTradeoffIsMutual) {
    PlantSpeciesRegistry registry;
    const auto grazer = Grazer();
    const auto hard_specialist = ArmoredHardPlantEater();
    const auto detox_specialist = DetoxSpecialist();

    EXPECT_GT(NetGain(grazer, registry.get(0)), NetGain(hard_specialist, registry.get(0)));
    EXPECT_GT(NetGain(grazer, registry.get(4)), NetGain(detox_specialist, registry.get(4)));
    EXPECT_GT(NetGain(hard_specialist, registry.get(5)), NetGain(grazer, registry.get(5)));
    EXPECT_GT(NetGain(detox_specialist, registry.get(6)), NetGain(grazer, registry.get(6)));
}

TEST(NicheEcologyLive, SameNicheCompetitionReducesFeedingMoreThanDissimilarNeighbors) {
    NicheEcologyFixture fixture;
    fixture.Initialize();
    const auto genome = fixture.create_test_genome(9001);
    auto& registry = fixture.app().registry();

    const auto alone = fixture.spawn_herbivore({20.0, 0.0, 20.0}, genome);
    DisableBrainControl(fixture, alone);
    registry.get<MetabolismComponent>(alone).energy = 20.0;
    registry.get<EcologicalTraitComponent>(alone) = Grazer();
    [[maybe_unused]] const auto alone_plant = fixture.spawn_plant({20.5, 0.0, 20.0}, 0, 10.0);
    const double alone_gain = FeedOnce(fixture, alone);

    const auto crowded = fixture.spawn_herbivore({40.0, 0.0, 20.0}, genome);
    DisableBrainControl(fixture, crowded);
    registry.get<MetabolismComponent>(crowded).energy = 20.0;
    registry.get<EcologicalTraitComponent>(crowded) = Grazer();
    [[maybe_unused]] const auto crowded_plant = fixture.spawn_plant({40.5, 0.0, 20.0}, 0, 10.0);
    for (int i = 0; i < 6; ++i) {
        const auto neighbor = fixture.spawn_herbivore({40.0 + std::cos(i), 0.0, 20.0 + std::sin(i)}, genome);
        DisableBrainControl(fixture, neighbor);
        registry.get<MetabolismComponent>(neighbor).energy = registry.get<MetabolismComponent>(neighbor).max_energy;
        registry.get<EcologicalTraitComponent>(neighbor) = Grazer();
    }
    const double crowded_gain = FeedOnce(fixture, crowded);

    const auto mixed = fixture.spawn_herbivore({60.0, 0.0, 20.0}, genome);
    DisableBrainControl(fixture, mixed);
    registry.get<MetabolismComponent>(mixed).energy = 20.0;
    registry.get<EcologicalTraitComponent>(mixed) = Grazer();
    [[maybe_unused]] const auto mixed_plant = fixture.spawn_plant({60.5, 0.0, 20.0}, 0, 10.0);
    for (int i = 0; i < 6; ++i) {
        const auto neighbor = fixture.spawn_herbivore({60.0 + std::cos(i), 0.0, 20.0 + std::sin(i)}, genome);
        DisableBrainControl(fixture, neighbor);
        registry.get<MetabolismComponent>(neighbor).energy = registry.get<MetabolismComponent>(neighbor).max_energy;
        registry.get<EcologicalTraitComponent>(neighbor) = ArmoredHardPlantEater();
    }
    const double mixed_gain = FeedOnce(fixture, mixed);

    EXPECT_GT(alone_gain, crowded_gain);
    EXPECT_GT(mixed_gain, crowded_gain);
}

TEST(NicheEcologyLive, V2ActiveAccessLimitsPlantDebitAndTransfersRawEnergyToGut) {
    NicheEcologyFixture better_fixture;
    NicheEcologyFixture active_fixture;
    better_fixture.Initialize();
    active_fixture.Initialize();

    const auto better_genome = better_fixture.create_test_genome(7771);
    const auto active_genome = active_fixture.create_test_genome(7771);
    auto& better_registry = better_fixture.app().registry();
    auto& active_registry = active_fixture.app().registry();
    const auto better_eater =
        better_fixture.spawn_herbivore({20.0, 0.0, 20.0}, better_genome);
    const auto active_eater =
        active_fixture.spawn_herbivore({20.0, 0.0, 20.0}, active_genome);
    DisableBrainControl(better_fixture, better_eater);
    DisableBrainControl(active_fixture, active_eater);

    EcologicalTraitComponent poor_access = Grazer();
    poor_access.reach = 0.2;
    poor_access.bite_force = 0.1;
    auto better_access = poor_access;
    better_access.reach = 2.2;
    better_access.bite_force = 1.8;
    better_registry.get<EcologicalTraitComponent>(better_eater) = better_access;
    active_registry.get<EcologicalTraitComponent>(active_eater) = poor_access;
    better_registry.get<MetabolismComponent>(better_eater).energy = 20.0;
    active_registry.get<MetabolismComponent>(active_eater).energy = 20.0;

    const auto better_plant =
        better_fixture.spawn_plant({20.5, 0.0, 20.0}, 5, 10.0);
    const auto active_plant =
        active_fixture.spawn_plant({20.5, 0.0, 20.0}, 5, 10.0);
    const double better_gain = FeedOnce(better_fixture, better_eater);
    const double active_gain = FeedOnce(active_fixture, active_eater);
    const double better_debit =
        10.0 - better_registry.get<PlantComponent>(better_plant).energy;
    const double active_debit =
        10.0 - active_registry.get<PlantComponent>(active_plant).energy;
    const auto& active_digestion =
        active_registry.get<DigestionComponent>(active_eater);

    EXPECT_GT(better_debit, 0.0);
    EXPECT_GT(active_debit, 0.0);
    EXPECT_NEAR(better_gain, better_debit, 1e-9);
    EXPECT_LT(active_debit, better_debit);
    EXPECT_NEAR(active_digestion.substrate_by_plant_species[5],
                active_debit,
                1e-9);
    EXPECT_NEAR(active_digestion.total_substrate(), active_debit, 1e-9);
    const auto& active_ledger =
        active_registry.get<EcologicalFitnessLedgerComponent>(active_eater);
    const auto resource_bucket = resource_bucket_for_species(
        active_fixture.app().world().plant_species_registry()->get(5));
    EXPECT_NEAR(active_ledger.gross_resource_energy[resource_bucket],
                active_debit,
                1e-9);
    EXPECT_DOUBLE_EQ(
        active_ledger.net_resource_energy[resource_bucket],
        0.0);
    EXPECT_NEAR(active_gain, active_debit, 1e-9);
}

TEST(NicheEcologyLive, RareDetoxSpecialistHasOpportunityNearUnderusedToxicPlants) {
    NicheEcologyFixture fixture;
    fixture.Initialize();
    const auto genome = fixture.create_test_genome(4242);
    auto& registry = fixture.app().registry();

    for (int i = 0; i < 8; ++i) {
        const auto common = fixture.spawn_herbivore({15.0 + std::cos(i), 0.0, 15.0 + std::sin(i)}, genome);
        DisableBrainControl(fixture, common);
        registry.get<MetabolismComponent>(common).energy = 20.0;
        registry.get<EcologicalTraitComponent>(common) = Grazer();
        [[maybe_unused]] const auto plant =
            fixture.spawn_plant({15.3 + std::cos(i), 0.0, 15.3 + std::sin(i)}, 0, 10.0);
    }

    const auto rare = fixture.spawn_herbivore({35.0, 0.0, 15.0}, genome);
    DisableBrainControl(fixture, rare);
    registry.get<MetabolismComponent>(rare).energy = 20.0;
    registry.get<EcologicalTraitComponent>(rare) = DetoxSpecialist();
    [[maybe_unused]] const auto toxic = fixture.spawn_plant({35.5, 0.0, 15.0}, 6, 12.0);

    const double rare_gain = FeedOnce(fixture, rare);
    const auto& signature = registry.get<EcologySignatureComponent>(rare);

    EXPECT_GT(rare_gain, 0.0);
    EXPECT_GT(signature.toxic_energy, 0.0);
    EXPECT_GT(signature.feeding_access_accum, 0.0);
}
