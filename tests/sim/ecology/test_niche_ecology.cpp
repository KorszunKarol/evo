#include <algorithm>
#include <array>
#include <cmath>

#include <gtest/gtest.h>

#include "evolution/sim/components.h"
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
    };
}

double NetGain(const EcologicalTraitComponent& creature, const PlantSpecies& plant) {
    return compute_trait_mediated_feeding(creature, plant.traits, 10.0, 10.0, 1.0).net_gain;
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
    auto& metabolism = registry.get<MetabolismComponent>(eater);
    const double before = metabolism.energy;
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
    return metabolism.energy - before;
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
    const auto toxic_low = compute_trait_mediated_feeding(low_detox, registry.get(6).traits, 10.0, 10.0, 1.0);
    const auto toxic_high = compute_trait_mediated_feeding(high_detox, registry.get(6).traits, 10.0, 10.0, 1.0);
    EXPECT_GT(toxic_high.net_gain, toxic_low.net_gain);
    EXPECT_LT(toxic_high.toxin_damage, toxic_low.toxin_damage);

    auto low_reach = Grazer();
    auto high_reach = low_reach;
    high_reach.reach = 2.2;
    EXPECT_GT(NetGain(high_reach, registry.get(3)), NetGain(low_reach, registry.get(3)));

    auto low_bite = Grazer();
    auto high_bite = low_bite;
    high_bite.bite_force = 1.8;
    EXPECT_GT(NetGain(high_bite, registry.get(5)), NetGain(low_bite, registry.get(5)));

    auto low_armor = Grazer();
    auto high_armor = low_armor;
    high_armor.armor = 1.2;
    const auto thorn_low = compute_trait_mediated_feeding(low_armor, registry.get(7).traits, 10.0, 10.0, 1.0);
    const auto thorn_high = compute_trait_mediated_feeding(high_armor, registry.get(7).traits, 10.0, 10.0, 1.0);
    EXPECT_LT(thorn_high.thorn_damage, thorn_low.thorn_damage);

    auto low_water = Grazer();
    auto high_water = low_water;
    high_water.water_mobility = 1.4;
    EXPECT_GT(compute_access_score(high_water, registry.get(2).traits),
              compute_access_score(low_water, registry.get(2).traits));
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

TEST(NicheEcologyLive, SameNicheCompetitionReducesFeedingMoreThanDissimilarNeighbors) {
    NicheEcologyFixture fixture;
    fixture.Initialize();
    const auto genome = fixture.create_test_genome(9001);
    auto& registry = fixture.app().registry();

    const auto alone = fixture.spawn_herbivore({20.0, 0.0, 20.0}, genome);
    registry.get<MetabolismComponent>(alone).energy = 20.0;
    registry.get<EcologicalTraitComponent>(alone) = Grazer();
    [[maybe_unused]] const auto alone_plant = fixture.spawn_plant({20.5, 0.0, 20.0}, 0, 10.0);
    const double alone_gain = FeedOnce(fixture, alone);

    const auto crowded = fixture.spawn_herbivore({40.0, 0.0, 20.0}, genome);
    registry.get<MetabolismComponent>(crowded).energy = 20.0;
    registry.get<EcologicalTraitComponent>(crowded) = Grazer();
    [[maybe_unused]] const auto crowded_plant = fixture.spawn_plant({40.5, 0.0, 20.0}, 0, 10.0);
    for (int i = 0; i < 6; ++i) {
        const auto neighbor = fixture.spawn_herbivore({40.0 + std::cos(i), 0.0, 20.0 + std::sin(i)}, genome);
        registry.get<MetabolismComponent>(neighbor).energy = registry.get<MetabolismComponent>(neighbor).max_energy;
        registry.get<EcologicalTraitComponent>(neighbor) = Grazer();
    }
    const double crowded_gain = FeedOnce(fixture, crowded);

    const auto mixed = fixture.spawn_herbivore({60.0, 0.0, 20.0}, genome);
    registry.get<MetabolismComponent>(mixed).energy = 20.0;
    registry.get<EcologicalTraitComponent>(mixed) = Grazer();
    [[maybe_unused]] const auto mixed_plant = fixture.spawn_plant({60.5, 0.0, 20.0}, 0, 10.0);
    for (int i = 0; i < 6; ++i) {
        const auto neighbor = fixture.spawn_herbivore({60.0 + std::cos(i), 0.0, 20.0 + std::sin(i)}, genome);
        registry.get<MetabolismComponent>(neighbor).energy = registry.get<MetabolismComponent>(neighbor).max_energy;
        registry.get<EcologicalTraitComponent>(neighbor) = ArmoredHardPlantEater();
    }
    const double mixed_gain = FeedOnce(fixture, mixed);

    EXPECT_GT(alone_gain, crowded_gain);
    EXPECT_GT(mixed_gain, crowded_gain);
}

TEST(NicheEcologyLive, RareDetoxSpecialistHasOpportunityNearUnderusedToxicPlants) {
    NicheEcologyFixture fixture;
    fixture.Initialize();
    const auto genome = fixture.create_test_genome(4242);
    auto& registry = fixture.app().registry();

    for (int i = 0; i < 8; ++i) {
        const auto common = fixture.spawn_herbivore({15.0 + std::cos(i), 0.0, 15.0 + std::sin(i)}, genome);
        registry.get<MetabolismComponent>(common).energy = 20.0;
        registry.get<EcologicalTraitComponent>(common) = Grazer();
        [[maybe_unused]] const auto plant =
            fixture.spawn_plant({15.3 + std::cos(i), 0.0, 15.3 + std::sin(i)}, 0, 10.0);
    }

    const auto rare = fixture.spawn_herbivore({35.0, 0.0, 15.0}, genome);
    registry.get<MetabolismComponent>(rare).energy = 20.0;
    registry.get<EcologicalTraitComponent>(rare) = DetoxSpecialist();
    [[maybe_unused]] const auto toxic = fixture.spawn_plant({35.5, 0.0, 15.0}, 6, 12.0);

    const double rare_gain = FeedOnce(fixture, rare);
    const auto& signature = registry.get<EcologySignatureComponent>(rare);

    EXPECT_GT(rare_gain, 0.0);
    EXPECT_GT(signature.toxic_energy, 0.0);
    EXPECT_GT(signature.feeding_access_accum, 0.0);
}
