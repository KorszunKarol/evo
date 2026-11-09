#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include "evolution/sim/components/core.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/disease_system.h"
#include "evolution/sim/hot/creature_frame_table.h"
#include "evolution/sim/simulation_context.h"

namespace evolution::sim {
namespace {

TEST(DiseaseMicrocosm, WellMixedContactFinalSizeMatchesMeasuredR0) {
    // Question: does the actual spatial-grid/contact/application path recover
    // the homogeneous SIR final size? Prediction: R0=2 infects about 80%.
    // Disable mutation, births, unrelated mortality and energetic limitation.
    // A steep recognition response makes acquired memory absorbing, so SIR's
    // removed-state assumption is true rather than merely approximated.
    constexpr std::size_t hosts = 384;
    constexpr std::size_t initial_cases = 8;
    constexpr std::size_t replicates = 4;
    constexpr double dt = 0.2;
    constexpr double target_r0 = 2.0;
    constexpr double tolerance = 0.08;
    const PathogenStrain strain{0xAAAAAAAAU, 0.35F, 1.0F, 1, 0};
    const ImmunityComponent immunity{{0U, 0U}, 0.2F};

    DiseaseConfig template_config;
    template_config.enabled = true;
    template_config.initial_infections = 0;
    template_config.spillover_rate = 0.0;
    template_config.recognition_width = 0.05;
    template_config.investment_resistance = 0.0;
    template_config.antigen_bit_mutation = 0.0;
    template_config.virulence_mutation_sd = 0.0;
    template_config.transmissibility_mutation_sd = 0.0;
    const double recognition = disease_recognition(strain.antigen, immunity, nullptr, template_config);
    const auto lifetime = advance_infection(template_config.initial_load, 0.0,
        recognition, immunity.investment, 1000.0, template_config);
    ASSERT_TRUE(lifetime.recovered);
    template_config.transmission_max *= target_r0 /
        ((hosts - 1) * disease_transmission_rate(strain, template_config) *
            lifetime.integrated_load * (1.0 - recognition));
    const double measured_r0 = (hosts - 1) * disease_transmission_rate(strain, template_config) *
        lifetime.integrated_load * (1.0 - recognition);
    ASSERT_NEAR(measured_r0, target_r0, 1e-12);

    double final_susceptible_sum = 0.0;
    for (std::size_t replicate = 0; replicate < replicates; ++replicate) {
        entt::registry registry;
        auto config = template_config;
        config.seed = 0x5349520000ULL + replicate;
        registry.ctx().emplace<DiseaseConfig>(config);
        auto& state = registry.ctx().emplace<DiseaseState>();
        state.introduction_done = true;
        state.total_infections = initial_cases;
        for (std::size_t index = 0; index < hosts; ++index) {
            const auto entity = registry.create();
            registry.emplace<EntityStableIdComponent>(entity, index + 1U);
            registry.emplace<TransformComponent>(entity, Vec3{});
            registry.emplace<ImmunityComponent>(entity, immunity);
            registry.emplace<ImmuneMemoryComponent>(entity);
            auto& metabolism = registry.emplace<MetabolismComponent>(entity);
            metabolism.energy = 1000000.0;
            metabolism.max_energy = metabolism.energy;
            if (index < initial_cases) {
                registry.emplace<InfectionComponent>(entity, strain, config.initial_load, 0.0);
            }
        }
        SimulationWorld world(registry);
        world.ensure_hot_frame_tables();
        rebuild_creature_frame_table(registry, *world.creature_frame_table(), 1, 1);
        DiseaseSystem system;
        bool extinct = false;
        for (std::size_t tick = 0; tick < 2000; ++tick) {
            SimulationContext context(registry, dt, tick * dt, tick,
                FramePhase::ResolveEcology, nullptr, &world);
            system.tick(context);
            if (registry.view<InfectionComponent>().empty()) {
                extinct = true;
                break;
            }
        }
        ASSERT_TRUE(extinct) << "replicate=" << replicate;
        EXPECT_EQ(state.total_deaths, 0U);
        EXPECT_EQ(state.total_infections, state.total_recoveries);
        ASSERT_LE(state.total_infections, hosts); // absorbing acquired memory
        final_susceptible_sum += 1.0 - static_cast<double>(state.total_infections) / hosts;
    }
    const double initial_susceptible = 1.0 - static_cast<double>(initial_cases) / hosts;
    double lo = 0.0, hi = initial_susceptible / measured_r0;
    for (int iteration = 0; iteration < 100; ++iteration) {
        const double mid = (lo + hi) * 0.5;
        if (mid < initial_susceptible * std::exp(-measured_r0 * (1.0 - mid))) lo = mid;
        else hi = mid;
    }
    const double expected = (lo + hi) * 0.5;
    const double observed = final_susceptible_sum / replicates;
    std::cout << "ECS SIR: R0=" << measured_r0 << " pooled_s_inf=" << observed
              << " expected_s_inf=" << expected << " absolute_error="
              << std::abs(observed - expected) << " tolerance=" << tolerance << '\n';
    RecordProperty("measured_R0", std::to_string(measured_r0));
    RecordProperty("observed_final_susceptible", std::to_string(observed));
    RecordProperty("expected_final_susceptible", std::to_string(expected));
    EXPECT_NEAR(observed, expected, tolerance);
}

} // namespace
} // namespace evolution::sim
