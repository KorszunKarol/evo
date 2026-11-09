#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
namespace {

TEST(DiseaseModel, RecognitionUsesBestReceptorAndAcquiredMemory) {
    DiseaseConfig config;
    ImmunityComponent immunity{{0U, 0xffffffffU}, 0.2F};
    EXPECT_EQ(antigen_match(0U, 0U), 32U);
    EXPECT_EQ(antigen_match(0U, 0xffffffffU), 0U);
    EXPECT_EQ(antigen_match(0U, 0x00ffffffU), 8U);
    EXPECT_NEAR(disease_recognition(0x00ffffffU, immunity, nullptr, config), 0.5, 1e-15);
    const double unprimed = disease_recognition(0x0000ffffU, immunity, nullptr, config);
    ImmuneMemoryComponent memory;
    memory.antigens[0] = 0x0000ffffU;
    memory.count = 1;
    EXPECT_GT(disease_recognition(0x0000ffffU, immunity, &memory, config), unprimed);
    EXPECT_NEAR(disease_recognition(0x0000ffffU, immunity, &memory, config),
                1.0 / (1.0 + std::exp(-4.0)), 1e-15);
}

TEST(DiseaseModel, MutationIsDeterministicBoundedAndHonorsDisabledMutation) {
    DiseaseConfig config;
    const PathogenStrain parent{0x12345678U, 0.95F, 0.05F, 17, 3};
    const auto a = mutate_pathogen(parent, config, 77);
    const auto b = mutate_pathogen(parent, config, 77);
    EXPECT_EQ(a.antigen, b.antigen);
    EXPECT_EQ(a.virulence, b.virulence);
    EXPECT_EQ(a.transmissibility, b.transmissibility);
    EXPECT_EQ(a.lineage, 17U);
    EXPECT_EQ(a.generation, 4U);
    for (std::uint64_t seed = 0; seed < 1000; ++seed) {
        const auto child = mutate_pathogen(parent, config, seed);
        EXPECT_GE(child.virulence, 0.0F);
        EXPECT_LE(child.virulence, 1.0F);
        EXPECT_GE(child.transmissibility, 0.0F);
        EXPECT_LE(child.transmissibility, 1.0F);
    }
    config.antigen_bit_mutation = 0;
    config.virulence_mutation_sd = 0;
    config.transmissibility_mutation_sd = 0;
    const auto unchanged = mutate_pathogen(parent, config, 99);
    EXPECT_EQ(unchanged.antigen, parent.antigen);
    EXPECT_EQ(unchanged.virulence, parent.virulence);
    EXPECT_EQ(unchanged.transmissibility, parent.transmissibility);
}

TEST(DiseaseModel, LoadAndHeatAreStepConsistentAcrossInductionAndRecovery) {
    DiseaseConfig config;
    for (double horizon : {0.1, 4.0, 8.05, 12.0, 30.0, 60.0}) {
        const auto one = advance_infection(0.05, 0.0, 0.03, 0.2, horizon, config);
        double load = 0.05, age = 0.0, integral = 0.0;
        bool recovered = false;
        constexpr unsigned steps = 600;
        for (unsigned n = 0; n < steps && !recovered; ++n) {
            const auto step = advance_infection(load, age, 0.03, 0.2,
                horizon / steps, config);
            load = step.load;
            age += step.elapsed;
            integral += step.integrated_load;
            recovered = step.recovered;
        }
        EXPECT_NEAR(load, one.load, 2e-12) << horizon;
        EXPECT_NEAR(integral, one.integrated_load, 2e-12) << horizon;
        EXPECT_NEAR(age, one.elapsed, 2e-11) << horizon;
        EXPECT_EQ(recovered, one.recovered) << horizon;
    }
}

TEST(DiseaseModel, ChronicEquilibriumWithoutInducedClearanceAndRecoveryWithIt) {
    DiseaseConfig config;
    config.adaptive_clearance = 0.0;
    const auto chronic = advance_infection(0.05, 0.0, 0.0, 0.2, 100.0, config);
    EXPECT_FALSE(chronic.recovered);
    EXPECT_NEAR(chronic.load, (config.growth_rate - config.clearance_base -
        0.2 * config.clearance_investment) / config.growth_rate, 1e-10);
    config.adaptive_clearance = 1.2;
    const auto recovered = advance_infection(0.05, 0.0, 0.0, 0.2, 100.0, config);
    EXPECT_TRUE(recovered.recovered);
    EXPECT_LT(recovered.elapsed, 30.0);
    EXPECT_DOUBLE_EQ(recovered.load, config.clear_load);
}

TEST(DiseaseSystem, OffSwitchAndMemoryRecoveryPreserveEnergyAccounting) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    auto& state = registry.ctx().emplace<DiseaseState>();
    config.initial_infections = 0;
    const auto entity = registry.create();
    registry.emplace<ImmunityComponent>(entity);
    registry.emplace<ImmuneMemoryComponent>(entity);
    registry.emplace<MetabolismComponent>(entity);
    PathogenStrain strain{0xffffffffU, 0.5F, 1.0F, 1, 0};
    EXPECT_FALSE(expose_to_pathogen(registry, entity, strain, 1.0, 1));
    EXPECT_FALSE(registry.all_of<InfectionComponent>(entity));
    config.enabled = true;
    config.recognition_midpoint = 1000.0;
    config.investment_resistance = 0.0;
    config.antigen_bit_mutation = 0;
    config.virulence_mutation_sd = 0;
    config.transmissibility_mutation_sd = 0;
    EXPECT_TRUE(expose_to_pathogen(registry, entity, strain, 1.0, 1));
    EXPECT_EQ(state.total_infections, 1U);
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    context.set_effective_dt(60.0);
    const auto expected = advance_infection(config.initial_load, 0.0, 0.0, 0.2F, 60.0, config);
    DiseaseSystem system;
    context.world().energy_economy().begin_tick(0, capture_legacy_energy_stocks(registry));
    system.tick(context);
    EXPECT_FALSE(registry.all_of<InfectionComponent>(entity));
    EXPECT_EQ(state.total_recoveries, 1U);
    EXPECT_EQ(registry.get<ImmuneMemoryComponent>(entity).count, 1U);
    EXPECT_EQ(registry.get<ImmuneMemoryComponent>(entity).antigens[0], strain.antigen);
    const double drain = config.max_energy_drain * strain.virulence * expected.integrated_load;
    EXPECT_NEAR(registry.get<MetabolismComponent>(entity).energy, 100.0 - drain, 1e-12);
    EXPECT_NEAR(context.world().energy_economy().frame()->tracked_storage_effects[
        static_cast<std::size_t>(EnergyFlowKind::DiseaseDissipation)], -drain, 1e-12);
}

TEST(DiseaseSystem, ImmediateLethalSettlementDoesNotReadDestroyedComponents) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.initial_infections = 0;
    const auto entity = registry.create();
    registry.emplace<ImmunityComponent>(entity);
    auto& metabolism = registry.emplace<MetabolismComponent>(entity);
    metabolism.energy = 0.001;
    registry.emplace<InfectionComponent>(entity, PathogenStrain{0xffffffffU, 1.0F, 1.0F, 1, 0}, 0.9, 1.0);
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    context.set_effective_dt(0.1);
    DiseaseSystem system;
    system.tick(context);
    EXPECT_FALSE(registry.valid(entity));
    EXPECT_EQ(registry.ctx().get<DiseaseState>().total_deaths, 1U);
}

TEST(DiseaseSystem, DeadPreyCannotBeExposedOrIntroducedOrUpdatedBeforeCommit) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.introduction_tick = 0;
    config.initial_infections = 10;
    const auto entity = registry.create();
    registry.emplace<ImmunityComponent>(entity);
    registry.emplace<MetabolismComponent>(entity);
    registry.emplace<HealthComponent>(entity).health = 0.0;
    EXPECT_FALSE(expose_to_pathogen(registry, entity, PathogenStrain{}, 1.0, 1));
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    DiseaseSystem system;
    system.tick(context);
    EXPECT_FALSE(registry.all_of<InfectionComponent>(entity));
    registry.emplace<InfectionComponent>(entity);
    system.tick(context);
    EXPECT_DOUBLE_EQ(registry.get<MetabolismComponent>(entity).energy, 100.0);
    EXPECT_DOUBLE_EQ(registry.get<InfectionComponent>(entity).time_infected, 0.0);
}

TEST(DiseaseSystem, ContactUsesBodyRadiiAndMargin) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.initial_infections = 0;
    config.recognition_midpoint = 1000.0;
    config.investment_resistance = 0.0;
    config.transmission_max = 1e6;
    config.antigen_bit_mutation = 0.0;
    config.virulence_mutation_sd = 0.0;
    config.transmissibility_mutation_sd = 0.0;
    std::array<entt::entity, 3> hosts;
    const std::array<double, 3> positions{0.0, 1.10, 1.30};
    for (std::size_t n = 0; n < hosts.size(); ++n) {
        hosts[n] = registry.create();
        registry.emplace<EntityStableIdComponent>(hosts[n], n + 1U);
        registry.emplace<TransformComponent>(hosts[n], Vec3{positions[n], 0.0, 0.0});
        registry.emplace<ImmunityComponent>(hosts[n]);
        registry.emplace<MetabolismComponent>(hosts[n]);
    }
    registry.emplace<InfectionComponent>(hosts[0], PathogenStrain{0xffffffffU, 1.0F, 1.0F, 1, 0}, 0.9, 1.0);
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    context.world().ensure_hot_frame_tables();
    rebuild_creature_frame_table(registry, *context.world().creature_frame_table(), 1, 1);
    context.set_effective_dt(0.1);
    DiseaseSystem system;
    system.tick(context);
    EXPECT_TRUE(registry.all_of<InfectionComponent>(hosts[1]));
    EXPECT_FALSE(registry.all_of<InfectionComponent>(hosts[2]));
    EXPECT_EQ(registry.get<InfectionComponent>(hosts[1]).strain.antigen, 0xffffffffU);
    EXPECT_DOUBLE_EQ(registry.get<InfectionComponent>(hosts[1]).time_infected, 0.0);
}

TEST(DiseaseSystem, RecoveryMemoryIsFixedFourAntigenRing) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.initial_infections = 0;
    const auto host = registry.create();
    registry.emplace<ImmunityComponent>(host);
    registry.emplace<MetabolismComponent>(host);
    registry.emplace<ImmuneMemoryComponent>(host);
    SimulationContext context(registry, 1.0 / 60.0, 0.0);
    DiseaseSystem system;
    for (std::uint32_t antigen = 10; antigen < 16; ++antigen) {
        registry.emplace<InfectionComponent>(host, PathogenStrain{antigen, 0.0F, 1.0F, antigen, 0},
                                            config.clear_load * 0.5, 0.0);
        system.tick(context);
    }
    const auto& memory = registry.get<ImmuneMemoryComponent>(host);
    EXPECT_EQ(memory.count, 4U);
    EXPECT_EQ(memory.next, 2U);
    EXPECT_EQ(memory.antigens, (std::array<std::uint32_t, 4>{14U, 15U, 12U, 13U}));
    EXPECT_EQ(registry.ctx().get<DiseaseState>().total_recoveries, 6U);
}

TEST(DiseaseSystem, UnitClearanceThresholdDoesNotInvertInitialLoadBounds) {
    entt::registry registry;
    auto& config = registry.ctx().emplace<DiseaseConfig>();
    config.enabled = true;
    config.clear_load = 1.0;
    config.recognition_midpoint = 1000.0;
    config.investment_resistance = 0.0;
    const auto host = registry.create();
    registry.emplace<ImmunityComponent>(host);
    registry.emplace<MetabolismComponent>(host);
    EXPECT_TRUE(expose_to_pathogen(registry, host, PathogenStrain{}, 1.0, 1));
    EXPECT_DOUBLE_EQ(registry.get<InfectionComponent>(host).load, 1.0);
}

} // namespace
} // namespace evolution::sim
