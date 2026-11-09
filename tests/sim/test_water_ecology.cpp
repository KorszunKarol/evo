#include "test_fixtures.h"
#include "evolution/sim/components/ecology.h"
#include "evolution/sim/components/energy.h"
#include "evolution/sim/components/plant.h"

#include <algorithm>

#include <gtest/gtest.h>

#include "evolution/sim/creature_death_settlement.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/environment/soil_volume.h"
#include "evolution/sim/environment/water_ecology_system.h"
#include "evolution/sim/population_monitor.h"

using namespace evolution::sim;
using namespace evolution::sim::test;

namespace {

class WaterEcologyFixture : public SimulationFixture {
public:
    using SimulationFixture::SetUp;
    using SimulationFixture::TearDown;
};

[[nodiscard]] Vec3 find_drinkable_position(const WaterMap& water_map, const Terrain& terrain) {
    for (int z = 0; z < water_map.height(); ++z) {
        for (int x = 0; x < water_map.width(); ++x) {
            const double wx = static_cast<double>(x) * water_map.cell_size();
            const double wz = static_cast<double>(z) * water_map.cell_size();
            const WaterZone zone = classify_water_zone(water_map, wx, wz);
            if (zone == WaterZone::Aquatic || zone == WaterZone::Shoreline) {
                return Vec3{wx, terrain.height(wx, wz), wz};
            }
        }
    }
    return Vec3{0.0, terrain.height(0.0, 0.0), 0.0};
}

[[nodiscard]] Vec3 find_dry_position(const WaterMap& water_map, const Terrain& terrain) {
    Vec3 best{0.0, terrain.height(0.0, 0.0), 0.0};
    double best_distance = -1.0;
    for (int z = 0; z < water_map.height(); ++z) {
        for (int x = 0; x < water_map.width(); ++x) {
            const double wx = static_cast<double>(x) * water_map.cell_size();
            const double wz = static_cast<double>(z) * water_map.cell_size();
            if (classify_water_zone(water_map, wx, wz) != WaterZone::Terrestrial) {
                continue;
            }
            const double distance = water_map.shore_distance(wx, wz);
            if (distance > best_distance) {
                best_distance = distance;
                best = Vec3{wx, terrain.height(wx, wz), wz};
            }
        }
    }
    return best;
}

}  // namespace

TEST(WaterEcology, HydrationDrainsDeterministically) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    const auto genome = fixture.create_test_genome(1);
    const entt::entity creature = fixture.spawn_herbivore({8.0, 0.0, 8.0}, genome);
    auto& registry = fixture.app().registry();
    auto& hydration = registry.emplace_or_replace<HydrationComponent>(creature);
    hydration.water = 10.0;
    hydration.max_water = 10.0;
    hydration.basal_thirst_rate = 1.0;
    hydration.movement_thirst_scale = 0.0;
    registry.emplace_or_replace<DrinkIntent>(creature, DrinkIntent{.request_drink = false});

    HydrationSystem system(CreatureHydrationConfig{.enabled = true, .max_water = 10.0, .basal_thirst_rate = 1.0});
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    system.tick(context);

    EXPECT_DOUBLE_EQ(registry.get<HydrationComponent>(creature).water, 9.0);
}

TEST(WaterEcology, DrinkingNearWaterRefillsHydration) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    const auto* water_map = fixture.app().world().water_map();
    const auto* terrain = fixture.app().world().terrain();
    ASSERT_NE(water_map, nullptr);
    ASSERT_NE(terrain, nullptr);
    const Vec3 water_pos = find_drinkable_position(*water_map, *terrain);

    const auto genome = fixture.create_test_genome(2);
    const entt::entity creature = fixture.spawn_herbivore(water_pos, genome);
    auto& registry = fixture.app().registry();
    auto& hydration = registry.emplace_or_replace<HydrationComponent>(creature);
    hydration.water = 2.0;
    hydration.max_water = 10.0;
    hydration.basal_thirst_rate = 0.0;
    hydration.movement_thirst_scale = 0.0;
    registry.emplace_or_replace<DrinkIntent>(
        creature,
        DrinkIntent{.request_drink = true, .reach = 2.0, .rate = 5.0, .drink_threshold = 0.9});

    HydrationSystem system(CreatureHydrationConfig{.enabled = true, .max_water = 10.0, .drink_rate = 5.0});
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    system.tick(context);

    EXPECT_GT(registry.get<HydrationComponent>(creature).water, 2.0);
    EXPECT_GT(registry.get<EcologicalFitnessLedgerComponent>(creature).drink_events, 0u);
}

TEST(WaterEcology, DehydrationCanKillCreature) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    const auto* water_map = fixture.app().world().water_map();
    const auto* terrain = fixture.app().world().terrain();
    ASSERT_NE(water_map, nullptr);
    ASSERT_NE(terrain, nullptr);
    const Vec3 dry_position = find_dry_position(*water_map, *terrain);
    const auto genome = fixture.create_test_genome(3);
    const entt::entity creature = fixture.spawn_herbivore(dry_position, genome);
    auto& registry = fixture.app().registry();
    auto& hydration = registry.emplace_or_replace<HydrationComponent>(creature);
    hydration.water = 0.0;
    hydration.max_water = 10.0;
    hydration.dry_time = 2.0;
    registry.emplace_or_replace<DrinkIntent>(creature, DrinkIntent{.request_drink = false});

    CreatureHydrationConfig config{};
    config.enabled = true;
    config.max_water = 10.0;
    config.critical_threshold = 0.5;
    config.lethal_dry_time_s = 1.0;
    HydrationSystem system(config);
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, nullptr, &fixture.app().world());
    system.tick(context);

    EXPECT_FALSE(registry.valid(creature));
}

TEST(WaterEcology, ZeroHealthDeathIsDeferredAndSettlesDuplicateRequestsOnce) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    const auto genome = fixture.create_test_genome(4);
    const entt::entity creature = fixture.spawn_herbivore({8.0, 0.0, 8.0}, genome);
    auto& registry = fixture.app().registry();
    auto& world = fixture.app().world();
    world.ensure_population_state(PopulationConfig{});

    auto& hydration = registry.emplace_or_replace<HydrationComponent>(creature);
    hydration.water = 10.0;
    hydration.max_water = 10.0;
    registry.get<HealthComponent>(creature).health = 0.0;

    CreatureHydrationConfig config{};
    config.enabled = true;
    config.max_water = 10.0;
    config.basal_thirst_rate = 0.0;
    config.movement_thirst_scale = 0.0;
    config.critical_threshold = 0.1;
    config.lethal_dry_time_s = 100.0;
    HydrationSystem system(config);
    FrameCommandBuffer commands;
    SimulationContext context(
        registry, 1.0, 0.0, 0, FramePhase::ResolveEcology, &commands, &world);

    system.tick(context);
    defer_creature_death_settlement(
        context, creature, DeathCause::DEHYDRATION);

    EXPECT_TRUE(registry.valid(creature));
    EXPECT_FALSE(registry.get<HydrationComponent>(creature).dehydrated);
    EXPECT_EQ(world.population_event_counters()->deaths_total, 0u);

    commands.apply(registry);

    EXPECT_FALSE(registry.valid(creature));
    EXPECT_EQ(world.population_event_counters()->deaths_total, 1u);
}

TEST(WaterEcology, PlantWaterStressChangesGrowth) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    const auto* water_map = fixture.app().world().water_map();
    const auto* terrain = fixture.app().world().terrain();
    ASSERT_NE(water_map, nullptr);
    ASSERT_NE(terrain, nullptr);
    const Vec3 dry_position = find_dry_position(*water_map, *terrain);
    auto& registry = fixture.app().registry();
    const entt::entity plant = fixture.spawn_plant(dry_position, 2, 1.0);
    registry.emplace_or_replace<PlantWaterComponent>(plant);
    if (auto* soil = fixture.app().world().soil_volume()) {
        for (int z = 0; z < soil->depth(); ++z) {
            for (int x = 0; x < soil->width(); ++x) {
                soil->at(x, 0, z).nitrogen = 10.0F;
            }
        }
    }
    if (auto* volume = fixture.app().world().soil_volume()) {
        for (int z = 0; z < volume->depth(); ++z) {
            for (int y = 0; y < volume->height(); ++y) {
                for (int x = 0; x < volume->width(); ++x) {
                    auto voxel = volume->at(x, y, z);
                    voxel.nitrogen = 10.0F;
                    voxel.water = 0.0F;
                }
            }
        }
    }

    PlantWaterEcologyConfig water_config{};
    water_config.enabled = true;
    water_config.min_growth_multiplier = 0.10;
    water_config.max_growth_multiplier = 1.20;
    water_config.shore_recharge_radius = 1.0;
    PlantGrowthSystem water_growth(1.0, water_config);
    PlantGrowthSystem legacy_growth(1.0);

    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::WorldUpdate, nullptr, &fixture.app().world());
    legacy_growth.tick(context);
    const double legacy_energy = registry.get<PlantComponent>(plant).energy;

    registry.get<PlantComponent>(plant).energy = 1.0;
    water_growth.tick(context);
    const double water_energy = registry.get<PlantComponent>(plant).energy;

    EXPECT_NEAR(registry.get<PlantWaterComponent>(plant).growth_multiplier,
                water_config.min_growth_multiplier,
                0.15);
    EXPECT_LT(water_energy, legacy_energy);
}

TEST(WaterEcology, DirtySoilWaterColumnBypassesInactiveCadence) {
    WaterEcologyFixture fixture;
    fixture.SetUp();
    auto* soil = fixture.app().world().soil_volume();
    const auto* water_map = fixture.app().world().water_map();
    ASSERT_NE(soil, nullptr);
    ASSERT_NE(water_map, nullptr);

    for (int z = 0; z < soil->depth(); ++z) {
        for (int y = 0; y < soil->height(); ++y) {
            for (int x = 0; x < soil->width(); ++x) {
                auto voxel = soil->at(x, y, z);
                voxel.water = 0.0F;
            }
        }
    }

    constexpr std::uint32_t interval = 32;
    int dirty_x = -1;
    int dirty_z = -1;
    int clean_x = -1;
    int clean_z = -1;
    for (int z = 1; z < soil->depth(); ++z) {
        for (int x = 1; x < soil->width(); ++x) {
            const double wx = static_cast<double>(x) * soil->voxel_size();
            const double wz = static_cast<double>(z) * soil->voxel_size();
            if (classify_water_zone(*water_map, wx, wz) != WaterZone::Terrestrial ||
                water_map->shore_distance(wx, wz) <= 1.0) {
                continue;
            }
            const std::uint32_t tile = static_cast<std::uint32_t>(z * soil->width() + x);
            if ((tile % interval) == 0) {
                continue;
            }
            if (dirty_x < 0) {
                dirty_x = x;
                dirty_z = z;
            } else {
                clean_x = x;
                clean_z = z;
                break;
            }
        }
        if (clean_x >= 0) {
            break;
        }
    }
    ASSERT_GE(dirty_x, 0);
    ASSERT_GE(clean_x, 0);

    soil->mark_soil_water_active_region(
        Vec3{static_cast<double>(dirty_x) * soil->voxel_size(), 0.0,
             static_cast<double>(dirty_z) * soil->voxel_size()},
        0);

    PlantWaterEcologyConfig config{};
    config.enabled = true;
    config.soil_water_max = 10.0;
    config.rain_regen_rate = 1.0;
    config.evaporation_rate = 0.0;
    config.shore_recharge_radius = 0.1;
    config.soil_update_interval_ticks = interval;
    SoilWaterSystem system(config);

    auto& registry = fixture.app().registry();
    SimulationContext context(registry, 1.0, 0.0, 0, FramePhase::WorldUpdate, nullptr, &fixture.app().world());
    system.tick(context);

    EXPECT_GT(soil->at(dirty_x, 0, dirty_z).water, 0.0F);
    EXPECT_FLOAT_EQ(soil->at(clean_x, 0, clean_z).water, 0.0F);
}

TEST(WaterEcology, SoilWaterApproachesFiniteTerrestrialFieldCapacity) {
    entt::registry registry;
    SimulationWorld world(registry);
    SoilVolumeConfig soil_config{};
    soil_config.width = 1;
    soil_config.height = 1;
    soil_config.depth = 1;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));

    PlantWaterEcologyConfig config{};
    config.enabled = true;
    config.soil_water_max = 10.0;
    config.rain_regen_rate = 0.25;
    config.evaporation_rate = 0.05;
    SoilWaterSystem system(config);

    for (std::uint64_t tick = 0; tick < 2000; ++tick) {
        SimulationContext context(
            registry,
            0.1,
            static_cast<double>(tick) * 0.1,
            tick,
            FramePhase::WorldUpdate,
            nullptr,
            &world);
        system.tick(context);
    }

    const double expected = 3.5 * config.rain_regen_rate /
                            (config.rain_regen_rate + config.evaporation_rate);
    EXPECT_NEAR(world.soil_volume()->at(0, 0, 0).water, expected, 0.02);
    EXPECT_LT(world.soil_volume()->at(0, 0, 0).water,
              config.soil_water_max * 0.5);
}

TEST(WaterEcology, CachedRechargeMatchesDirectSamplingAcrossMapAndGridChanges) {
    entt::registry registry;
    SimulationWorld world(registry);
    TerrainConfig terrain_config{};
    terrain_config.width_cells = 16;
    terrain_config.height_cells = 16;
    Terrain terrain(terrain_config);
    WaterConfig map_config{};
    map_config.width_cells = 16;
    map_config.height_cells = 16;
    SoilVolumeConfig soil_config{};
    soil_config.width = 9;
    soil_config.depth = 7;
    soil_config.height = 2;
    world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));

    PlantWaterEcologyConfig config{};
    config.enabled = true;
    config.soil_update_interval_ticks = 4;
    SoilWaterSystem system(config);
    constexpr double dt = 0.125;
    for (std::uint64_t tick = 0; tick < 32; ++tick) {
        // Include absence, addition, replacement without an intervening tick,
        // removal, and changes to both grid geometry and sampling coordinates.
        if (tick == 4 || tick == 12) {
            world.set_water_map(nullptr);
            map_config.water_level_percentile = tick == 4 ? 0.9 : 0.1;
            world.set_water_map(std::make_unique<WaterMap>(map_config, terrain));
        }
        if (tick == 20) world.set_water_map(nullptr);
        if (tick == 24 || tick == 28) {
            if (tick == 24) soil_config.width = 11;
            soil_config.voxel_size = tick == 24 ? 0.5 : 2.0;
            world.set_soil_volume(std::make_unique<SoilVolume>(soil_config));
        }
        auto& soil = *world.soil_volume();
        const int dirty_x = static_cast<int>(tick % soil.width());
        const int dirty_z = static_cast<int>(tick % soil.depth());
        soil.mark_soil_water_active_region(
            Vec3{dirty_x * soil.voxel_size(), 0.0, dirty_z * soil.voxel_size()}, 0);
        // Independent reference: direct terrain queries and cadence selection.
        std::vector<float> expected;
        const auto* map = world.water_map();
        const float max_water = static_cast<float>(std::max(0.1, config.soil_water_max));
        for (int z = 0; z < soil.depth(); ++z) {
            for (int x = 0; x < soil.width(); ++x) {
                double access = 0.0;
                if (map != nullptr) {
                    const double wx = x * soil.voxel_size();
                    const double wz = z * soil.voxel_size();
                    const auto zone = classify_water_zone(*map, wx, wz);
                    access = zone == WaterZone::Aquatic ? 1.0 :
                             zone == WaterZone::Shoreline ? 0.9 :
                             std::clamp(1.0 - map->shore_distance(wx, wz) /
                                        std::max(0.1, config.shore_recharge_radius), 0.0, 1.0);
                }
                const bool active = access > 0.0 || (x == dirty_x && z == dirty_z);
                const auto tile = static_cast<std::uint64_t>(z * soil.width() + x);
                float result = soil.at(x, 0, z).water;
                if (active || tile % config.soil_update_interval_ticks ==
                                  tick % config.soil_update_interval_ticks) {
                    const double step = active ? dt : dt * config.soil_update_interval_ticks;
                    const double current = std::clamp(static_cast<double>(result), 0.0,
                                                      static_cast<double>(max_water));
                    const double capacity = static_cast<double>(max_water) * (0.35 + 0.65 * access);
                    const double recharge = config.rain_regen_rate * std::max(0.0, capacity - current) * step;
                    const double evaporation = config.evaporation_rate * current * (1.0 - 0.35 * access) * step;
                    result = static_cast<float>(std::clamp(current + recharge - evaporation,
                                                          0.0, static_cast<double>(max_water)));
                }
                expected.push_back(result);
            }
        }
        SimulationContext context(registry, dt, tick * dt, tick,
                                  FramePhase::WorldUpdate, nullptr, &world);
        system.tick(context);
        for (int z = 0; z < soil.depth(); ++z) {
            for (int x = 0; x < soil.width(); ++x) {
                EXPECT_EQ(soil.at(x, 0, z).water, expected[z * soil.width() + x])
                    << "tick=" << tick << " x=" << x << " z=" << z;
            }
        }
    }
}
