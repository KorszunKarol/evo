#include <algorithm>
#include <cmath>
#include <vector>
#include <tuple>
#include "evolution/sim/job_system.h"

#include <gtest/gtest.h>

#include "evolution/genetics/genome_storage.h"
#include "evolution/sim/components.h"
#include "evolution/sim/derived_state_refresh_system.h"
#include "evolution/sim/environment/environment_bootstrap.h"
#include "evolution/sim/environment/feeding_system.h"
#include "evolution/sim/environment/plant_systems.h"
#include "evolution/sim/scenario.h"
#include "evolution/sim/simulation_app.h"

using namespace evolution::sim;

namespace {

struct PlantSample {
    Vec3 pos{};
    double radius{0.0};
};

double planar_distance_sq(const Vec3& a, const Vec3& b) {
    const double dx = a.x - b.x;
    const double dz = a.z - b.z;
    return dx * dx + dz * dz;
}

void refresh_derived_state(entt::registry& registry, SimulationWorld* world = nullptr) {
    DerivedStateRefreshSystem refresh;
    SimulationContext context(
        registry, 1.0 / 60.0, 0.0, 0, FramePhase::RefreshDerivedState, nullptr, world);
    refresh.tick(context);
}

}  // namespace

TEST(ScenarioBootstrapFeeding, HerbivoresSpawnWithReachablePlants) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;

    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 512;
    scenario.environment.terrain.height_cells = 512;
    scenario.environment.terrain.cell_size = 2.0;
    scenario.environment.terrain.elevation_scale = 18.0;
    scenario.environment.terrain.base_frequency = 0.004;
    scenario.environment.terrain.seed = 2025;

    scenario.environment.soil.width_cells = 256;
    scenario.environment.soil.height_cells = 256;
    scenario.environment.soil.cell_size = 4.0;
    scenario.environment.soil.max_nutrient = 12.0F;
    scenario.environment.soil.baseline_nutrient = 5.0F;

    scenario.environment.plants.initial_count = 800;
    scenario.environment.plants.seed = 1337;
    scenario.initial_population = 24;
    scenario.genome_seed = 0xDEADBEEF;

    initialize_environment(app.registry(), app.world(), scenario.environment);
    seed_initial_plants(app.registry(), app.world(), scenario.environment);
    seed_initial_population(app.registry(), app.world(), storage, scenario);

    auto& registry = app.registry();

    std::vector<PlantSample> plants;
    auto plant_view = registry.view<TransformComponent, PlantComponent>();
    plants.reserve(plant_view.size_hint());
    for (auto entity : plant_view) {
        const auto& plant = plant_view.get<PlantComponent>(entity);
        if (!plant.alive) {
            continue;
        }
        plants.push_back(PlantSample{
            .pos = plant_view.get<TransformComponent>(entity).position,
            .radius = plant.radius,
        });
    }

    ASSERT_FALSE(plants.empty());

    std::size_t herbivore_count = 0;
    std::size_t reachable_count = 0;
    auto creature_view =
        registry.view<TransformComponent, FeedingIntent, DietComponent, HerbivoreTag>();
    for (auto entity : creature_view) {
        const auto& transform = creature_view.get<TransformComponent>(entity);
        const auto& intent = creature_view.get<FeedingIntent>(entity);
        const auto& diet = creature_view.get<DietComponent>(entity);
        if (diet.type != DietType::Herbivore) {
            continue;
        }

        ++herbivore_count;
        const double reach_sq = (intent.reach + 1.0) * (intent.reach + 1.0);
        const bool found = std::any_of(plants.begin(),
                                       plants.end(),
                                       [&](const PlantSample& plant) {
                                           const double dist_sq = planar_distance_sq(transform.position, plant.pos);
                                           return dist_sq <= reach_sq;
                                       });
        if (found) {
            ++reachable_count;
        }
    }

    ASSERT_GT(herbivore_count, 0u);
    EXPECT_GE(reachable_count, herbivore_count / 2u);
}

TEST(ScenarioBootstrapFeeding, FeedingTransfersEnergyAfterBootstrap) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;

    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 512;
    scenario.environment.terrain.height_cells = 512;
    scenario.environment.terrain.cell_size = 2.0;
    scenario.environment.terrain.elevation_scale = 18.0;
    scenario.environment.terrain.base_frequency = 0.004;
    scenario.environment.terrain.seed = 2025;

    scenario.environment.soil.width_cells = 256;
    scenario.environment.soil.height_cells = 256;
    scenario.environment.soil.cell_size = 4.0;
    scenario.environment.soil.max_nutrient = 12.0F;
    scenario.environment.soil.baseline_nutrient = 5.0F;

    scenario.environment.plants.initial_count = 800;
    scenario.environment.plants.seed = 1337;
    scenario.initial_population = 24;
    scenario.genome_seed = 0xDEADBEEF;

    initialize_environment(app.registry(), app.world(), scenario.environment);
    seed_initial_plants(app.registry(), app.world(), scenario.environment);
    seed_initial_population(app.registry(), app.world(), storage, scenario);

    auto& registry = app.registry();
    refresh_derived_state(registry, &app.world());

    auto hungry_view = registry.view<MetabolismComponent, DietComponent>();
    for (auto entity : hungry_view) {
        auto& metabolism = hungry_view.get<MetabolismComponent>(entity);
        const auto& diet = hungry_view.get<DietComponent>(entity);
        if (diet.type == DietType::Herbivore) {
            metabolism.energy = metabolism.max_energy * 0.5;
            registry.get<FeedingIntent>(entity).request_eat = true;
            auto& decision = app.ai_state().decisions.get_or_create(entity);
            decision.eat = true;
            decision.eat_source = ActionSource::Brain;
            decision.valid = true;
            decision.fresh_this_tick = true;
            decision.last_update_tick = app.tick_count();
            decision.age_s = 0.0;
            decision.meta.valid = true;
            decision.meta.fresh_this_tick = true;
            decision.meta.last_update_tick = app.tick_count();
            decision.meta.age_s = 0.0;
        }
    }

    FeedingSystem feeding;
    SimulationContext context(
        registry,
        0.016666666666666666,
        0.0,
        0,
        FramePhase::ResolveEcology,
        nullptr,
        &app.world(),
        &app.ai_state());
    feeding.tick(context);

    const auto* stats = app.world().feeding_statistics();
    ASSERT_NE(stats, nullptr);
    EXPECT_GT(stats->energy_transferred_last_tick, 0.0);
}

TEST(ScenarioBootstrapFeeding, InitialBrainKindFilterCanSeedEvoRnnOnlyPopulation) {
    SimulationApp app;
    evolution::genetics::GenomeStorage storage;

    SimulationScenario scenario{};
    scenario.environment.terrain.width_cells = 64;
    scenario.environment.terrain.height_cells = 64;
    scenario.environment.terrain.cell_size = 2.0;
    scenario.environment.terrain.seed = 20260425;
    scenario.environment.soil.width_cells = 32;
    scenario.environment.soil.height_cells = 32;
    scenario.environment.soil.cell_size = 4.0;
    scenario.environment.plants.initial_count = 80;
    scenario.environment.plants.seed = 20260426;
    scenario.initial_population = 12;
    scenario.genome_seed = 20260427;
    scenario.initial_brain_kind = InitialBrainKind::EvoRnn;

    initialize_environment(app.registry(), app.world(), scenario.environment);
    seed_initial_plants(app.registry(), app.world(), scenario.environment);
    seed_initial_population(app.registry(), app.world(), storage, scenario);

    std::size_t creature_count = 0;
    auto view = app.registry().view<GenomeHandleComponent, BrainComponent>();
    for (auto entity : view) {
        const auto& handle = view.get<GenomeHandleComponent>(entity);
        const auto& brain = view.get<BrainComponent>(entity);
        const auto* genome = storage.get(handle.id);
        ASSERT_NE(genome, nullptr);
        EXPECT_EQ(brain.kind, BrainComponent::Kind::EvoRnn);
        EXPECT_EQ(genome->brain_kind(), evolution::genome::BrainKind::EvoRnn);
        EXPECT_NE(genome->evornn(), nullptr);
        ++creature_count;
    }

    EXPECT_EQ(creature_count, scenario.initial_population);
}

TEST(ScenarioBootstrapFeeding, ParallelGeometryPreservesPerResourceAlignmentAndActorOrder) {
    std::vector<std::tuple<EntityStableId, EntityStableId, float, float>> reference;
    for (const std::uint32_t workers : {0U, 4U}) {
        SimulationApp app;
        auto& registry = app.registry();
        auto& world = app.world();
        world.initialize_spatial_indexes(2.0, 8, 8, 2.0);
        for (std::uint32_t i = 0; i < 128; ++i) {
            const auto entity = registry.create();
            registry.emplace<EntityStableIdComponent>(entity, EntityStableIdComponent{i + 1});
            registry.emplace<TransformComponent>(entity, TransformComponent{Vec3{4.0, 0.0, 4.0}});
            registry.emplace<MetabolismComponent>(entity, MetabolismComponent{.energy = 20.0, .max_energy = 100.0});
            registry.emplace<DietComponent>(entity, DietComponent{DietType::Herbivore});
            registry.emplace<FeedingIntent>(entity, FeedingIntent{.request_eat = i != 127, .reach = 2.0, .rate = 1.0});
            auto& digestion = registry.emplace<DigestionComponent>(entity);
            digestion.capacity = std::max(8.0, registry.get<MetabolismComponent>(entity).max_energy * 0.35);
            digestion.digestion_rate = std::max(1.0, 1.0 * (0.38 + 0.22 * std::clamp((1.0 - 0.45) / 1.0, 0.0, 1.0)));
            registry.emplace<KinematicsComponent>(entity).linear_velocity = Vec3{1.0, 0.0, 0.0};
            registry.emplace<ForagingState>(entity).target = 1001;
        }
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto entity = registry.create();
            registry.emplace<EntityStableIdComponent>(entity, EntityStableIdComponent{1000 + i});
            registry.emplace<TransformComponent>(entity, TransformComponent{Vec3{3.0 + 2.0 * i, 0.0, 4.0}});
            auto& plant = registry.emplace<PlantComponent>(entity);
            plant.energy = plant.max_energy = 1000.0;
            plant.radius = 0.5;
            plant.alive = true;
        }
        DerivedStateRefreshSystem refresh;
        SimulationContext publication(registry, 1.0 / 60.0, 0.0, 0,
            FramePhase::RefreshDerivedState, nullptr, &world, &app.ai_state());
        refresh.tick(publication);
        JobSystem jobs(JobSystemConfig{.worker_count = workers, .serial_mode = workers == 0});
        FeedingSystem::Tuning tuning;
        tuning.enable_debug = false;
        tuning.mode = FeedingMode::ProbabilisticInteraction;
        FeedingSystem feeding(tuning);
        SimulationContext context(registry, 1.0 / 60.0, 0.0, 0,
            FramePhase::Physics, nullptr, &world, &app.ai_state(), &jobs);
        feeding.tick(context);
        for (const auto& proposal : app.ai_state().feeding_proposals) {
            if (proposal.attempt_sequence == 0) {
                EXPECT_EQ(proposal.resource, 1001U);
            }
        }
        const auto& contacts = app.ai_state().feeding_contacts;
        ASSERT_EQ(contacts.size(), 254U);
        EXPECT_EQ(contacts.front().consumer, 127U);
        EXPECT_EQ(contacts.back().consumer, 1U);
        std::vector<std::tuple<EntityStableId, EntityStableId, float, float>> actual;
        for (const auto& contact : contacts) {
            EXPECT_NE(contact.consumer, 128U);
            EXPECT_EQ(contact.alignment, contact.resource == 1000 ? 0.0F : 1.0F);
            EXPECT_EQ(contact.distance, 1.0F);
            actual.emplace_back(contact.consumer, contact.resource, contact.distance, contact.alignment);
        }
        if (workers == 0) reference = actual;
        else {
            EXPECT_EQ(actual, reference);
            EXPECT_GT(jobs.stats().queue_depth_max, 0U);
        }
        // Reuse the same system with changed inputs: retained output capacity
        // must not retain contacts or alignments from the preceding tick.
        for (const auto entity : registry.view<KinematicsComponent>()) {
            registry.get<KinematicsComponent>(entity).linear_velocity.x = -1.0;
        }
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 254U);
        for (const auto& contact : app.ai_state().feeding_contacts) {
            EXPECT_NE(contact.consumer, 128U);
            EXPECT_EQ(contact.alignment, contact.resource == 1000 ? 1.0F : 0.0F);
        }
        entt::entity right_plant = entt::null;
        for (const auto entity : registry.view<PlantComponent>()) {
            if (registry.get<EntityStableIdComponent>(entity).id == 1001) right_plant = entity;
        }
        ASSERT_TRUE(right_plant != entt::null);
        // Movement within the same cell must use current distance on a cache hit.
        registry.get<TransformComponent>(right_plant).position.x = 5.5;
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 254U);
        for (const auto& contact : app.ai_state().feeding_contacts) {
            EXPECT_EQ(contact.distance, contact.resource == 1001 ? 1.5F : 1.0F);
        }
        // Moving a resource between cells invalidates the cached row lists.
        registry.get<TransformComponent>(right_plant).position.x = 12.0;
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 127U);
        for (const auto& contact : app.ai_state().feeding_contacts) EXPECT_EQ(contact.resource, 1000U);
        // A replacement handle must not inherit its predecessor's cached row.
        registry.destroy(right_plant);
        const auto replacement = registry.create();
        registry.emplace<EntityStableIdComponent>(replacement, EntityStableIdComponent{2000});
        registry.emplace<TransformComponent>(replacement, TransformComponent{Vec3{5.0, 0.0, 4.0}});
        auto& replacement_plant = registry.emplace<PlantComponent>(replacement);
        replacement_plant.energy = replacement_plant.max_energy = 1000.0;
        replacement_plant.radius = 0.5;
        replacement_plant.alive = true;
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 254U);
        for (const auto& contact : app.ai_state().feeding_contacts) EXPECT_NE(contact.resource, 1001U);
        // Changing the consumer query cells must refresh even with unchanged plants.
        for (const auto entity : registry.view<FeedingIntent>()) {
            registry.get<TransformComponent>(entity).position.x = 7.0;
        }
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 127U);
        for (const auto& contact : app.ai_state().feeding_contacts) {
            EXPECT_EQ(contact.resource, 2000U);
            EXPECT_EQ(contact.distance, 2.0F);
        }
        // Empty and then smaller eligible sets must not merge old worker slots.
        for (const auto entity : registry.view<FeedingIntent>()) {
            registry.get<FeedingIntent>(entity).request_eat = false;
        }
        refresh.tick(publication);
        feeding.tick(context);
        EXPECT_TRUE(app.ai_state().feeding_contacts.empty());
        EXPECT_TRUE(app.ai_state().feeding_proposals.empty());
        for (const auto entity : registry.view<FeedingIntent>()) {
            registry.get<FeedingIntent>(entity).request_eat =
                registry.get<EntityStableIdComponent>(entity).id <= 10;
        }
        refresh.tick(publication);
        feeding.tick(context);
        ASSERT_EQ(app.ai_state().feeding_contacts.size(), 10U);
        for (const auto& contact : app.ai_state().feeding_contacts) {
            EXPECT_LE(contact.consumer, 10U);
            EXPECT_EQ(contact.resource, 2000U);
        }
    }
}
