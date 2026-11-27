#include <cmath>
#include "evolution/sim/components/brain.h"
#include "evolution/sim/components/core.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/lifecycle.h"
#include "evolution/sim/components/perception.h"
#include "evolution/sim/components/plant.h"
#include <memory>

#include <gtest/gtest.h>

#include "evolution/sim/environment/soil_volume.h"
#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/ecological_memory.h"
#include "evolution/sim/environment/environment.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/frame_ai_state.h"
#include "evolution/sim/metabolism_system.h"
#include "evolution/sim/motor_system.h"
#include "evolution/sim/perception/vision_system.h"
#include "evolution/sim/simulation_context.h"
#include "evolution/sim/simulation_world.h"

using namespace evolution::sim;

namespace {

EcologicalMemoryConfig test_config() {
    EcologicalMemoryConfig config{};
    config.enabled = true;
    config.width_cells = 8;
    config.height_cells = 8;
    config.cell_size = 1.0;
    config.half_life_s.fill(10.0);
    config.diffusion.fill(0.0);
    config.max_value.fill(4.0);
    config.telemetry_interval_ticks = 1;
    return config;
}

}  // namespace

TEST(EcologicalMemoryField, DepositsClampAndSampleByWorldPosition) {
    EcologicalMemoryField field(test_config());
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{2.2, 0.0, 3.8}, 1.5);
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{2.2, 0.0, 3.8}, 10.0);

    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Traffic, Vec3{2.1, 0.0, 3.1}), 4.0);
    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Grazing, Vec3{2.1, 0.0, 3.1}), 0.0);
}

TEST(EcologicalMemoryField, IgnoresNonFiniteAndOutOfBoundsDeposits) {
    EcologicalMemoryField field(test_config());
    field.deposit(EcologicalMemoryTrace::Danger, Vec3{std::nan(""), 0.0, 1.0}, 2.0);
    field.deposit(EcologicalMemoryTrace::Danger, Vec3{-1.0, 0.0, 1.0}, 2.0);

    const auto telemetry = field.summarize_and_reset_interval(0.0);
    const auto& danger = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::Danger)];
    EXPECT_DOUBLE_EQ(danger.max, 0.0);
    EXPECT_EQ(danger.active_cells, 0U);
}

TEST(EcologicalMemoryField, DecaysByHalfLifeDeterministically) {
    auto config = test_config();
    config.half_life_s[static_cast<std::size_t>(EcologicalMemoryTrace::Grazing)] = 2.0;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::Grazing, Vec3{1.0, 0.0, 1.0}, 4.0);
    field.update(2.0);

    EXPECT_NEAR(field.sample(EcologicalMemoryTrace::Grazing, Vec3{1.0, 0.0, 1.0}), 2.0, 1e-5);
}

TEST(EcologicalMemoryField, DiffusionStaysFiniteAndIndependent) {
    auto config = test_config();
    config.diffusion[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)] = 0.20;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::CorpseNutrients, Vec3{4.0, 0.0, 4.0}, 4.0);
    field.update(0.1);

    const auto telemetry = field.summarize_and_reset_interval(0.0);
    const auto& corpse = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)];
    const auto& traffic = telemetry.traces[static_cast<std::size_t>(EcologicalMemoryTrace::Traffic)];
    EXPECT_TRUE(std::isfinite(corpse.max));
    EXPECT_LE(corpse.max, 4.0);
    EXPECT_GT(corpse.active_cells, 1U);
    EXPECT_DOUBLE_EQ(traffic.max, 0.0);
}

TEST(EcologicalMemorySystems, PlantGrowthDependsOnDaylightAndSoilNitrogen) {
    auto grow = [](float nitrogen, double time) {
        entt::registry registry;
        SimulationWorld world(registry);
        auto soil = std::make_unique<SoilVolume>(SoilVolumeConfig{
            .width = 1, .height = 1, .depth = 1, .voxel_size = 4.0});
        soil->at(0, 0, 0).nitrogen = nitrogen;
        world.set_soil_volume(std::move(soil));
        const auto entity = registry.create();
        registry.emplace<TransformComponent>(entity, TransformComponent{Vec3{0.0, 0.0, 0.0}});
        auto& plant = registry.emplace<PlantComponent>(entity);
        plant.energy = 1.0;
        SimulationContext context(registry, 1.0, time, 0, FramePhase::WorldUpdate, nullptr, &world);
        PlantGrowthSystem growth(1.0);
        growth.tick(context);
        EXPECT_LE(plant.energy, plant.max_energy);
        return plant.energy;
    };
    const double noon = grow(10.0F, 0.0);
    const double night = grow(10.0F, 300.0);
    EXPECT_GT(noon, night);
    EXPECT_GT(night, 1.0);
    EXPECT_DOUBLE_EQ(grow(0.0F, 0.0), 1.0);
}

TEST(EcologicalMemorySystems, DisabledMemoryProducesNoInfluence) {
    auto config = test_config();
    config.enabled = false;
    EcologicalMemoryField field(config);
    field.deposit(EcologicalMemoryTrace::Traffic, Vec3{1.0, 0.0, 1.0}, 3.0);

    EXPECT_DOUBLE_EQ(field.sample(EcologicalMemoryTrace::Traffic, Vec3{1.0, 0.0, 1.0}), 0.0);
}
